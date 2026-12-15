package io.github.oshrialmog.kismetremote.source

import org.json.JSONException
import org.json.JSONObject
import java.time.Instant
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.Locale
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * kr-sonde's lines (native/krsonde.c) as Kismet's records and as the app's own actions:
 *
 * - a frame of a decoder becomes a JSON record of type "RADIOSONDE" on the dongle's rtl433
 *   source, in the contract's form (the app's docs: the RADIOSONDE JSON contract), for Kismet's
 *   RADIOSONDE phy (kismet/phy_radiosonde.cc). Only identifiers, positions and weather data: the decoders' auxiliary
 *   payloads (XDATA), configuration dumps and versions are dropped, and a value a decoder gives
 *   for "none" (a temperature below absolute zero, a burst timer of 65535) is left out. So is
 *   the GPS of a frame without a fix ([noFix]): an encrypted RS41-SGM's, whose position,
 *   altitude, speeds, heading and satellites rs41mod prints as zeros, and a date of 0000-00-00;
 *   one at 0, 0; an M10's with no satellites, which m10m20mod prints at 90 N, 0 E, 150 m, with
 *   the GPS receiver's placeholder date (2019-04-07: GPS week 2048), dropped too; and an
 *   iMet-4's with no satellites, which imet4iq prints as the GPS packet holds it, positions
 *   that wander hundreds of kilometres from the sonde. An iMet-4 keeps its time then: its GPS
 *   clock runs on, a second a frame, and its name is made of it.
 * - with [rfsensor] (off by default), each frame also as an rtl_433 record (type "RTL433"), which
 *   Kismet's RFSENSOR phy shows without any change to Kismet: the sonde's name, temperature and
 *   humidity, at the phone's position, as an interim;
 * - a request for the next window ({"kr":"tune"}), which the app hands the dongle;
 * - an error of kr-sonde's ({"kr":"error"}: a decoder it could not start), for Kismet's
 *   messages, the card and the log ([Problem]);
 * - the rest, what it scans and finds, for the card and the log.
 *
 * Nothing leaves the phone but to the user's own Kismet: no SondeHub, no other upload.
 *
 * An iMet-4 sends no serial. Its name is made of when it was switched on (its time less its frame
 * count: one frame a second from power-on, as radiosonde_auto_rx names them), in UTC, and its
 * frequency to 100 kHz, "IMET4-402.0-20261123T093512Z"; frames within 2 s of that switch-on time
 * and 100 kHz of that frequency are the same sonde, wherever kr-sonde finds it again (after a
 * loss, a restart, a window revisit). The names known are kept in [imets]: the app gives every
 * adapter the one table of its run ([ImetNames.app]), so that a reconnect to Kismet, a change on
 * the card (a new source) or another dongle that hears the same sonde keeps its name. [now] gives
 * the date to an iMet-4's time of day. imet4iq gives the time in the GPS time scale (ref_datetime
 * "GPS"), which runs [GPS_UTC_S] ahead of UTC: the name takes UTC, as its "Z" says. Without a
 * time, the name is the frequency to the kHz alone, "IMET4-401994".
 */
class SondeAdapter(
    private val rfsensor: Boolean = false,
    private val imets: ImetNames = ImetNames(),
    private val now: () -> Long = System::currentTimeMillis,
) {
    sealed interface Out
    /** A record for Kismet: its JSON type and the JSON */
    data class Record(val jsonType: String, val json: String) : Out
    /** Retune the dongle to [hz] */
    data class Tune(val hz: Long) : Out
    /** For the card */
    data class Status(val text: String) : Out
    /** For the debug log */
    data class Log(val text: String) : Out
    /** kr-sonde's error (a decoder it could not start), or frames the app does not send (outside the contract's frequencies): for the card's warning line, Kismet's messages, and the log at warning level */
    data class Problem(val text: String) : Out

    /** "last: RS41 S1234567 at 405.300 MHz, frame 1234, 12345 m", for the card */
    @Volatile var lastSonde: String? = null; private set

    fun adapt(line: String): List<Out> {
        val o = parse(line) ?: return if (line.isBlank()) emptyList() else listOf(Log(line.trim()))
        return when (o.optString("kr")) {
            "frame" -> frame(o)
            // a start, the first or one after a restart: what the card said of the last run is old
            "start" -> listOf(Log("kr-sonde: $line"), Status("scanning ${mhz(o.optLong("window_hz"))} MHz"))
            "tune" -> {
                val hz = o.optLong("freq_hz")
                if (hz <= 0) emptyList() else listOf(Tune(hz), Status("scanning ${mhz(hz)} MHz"), Log("kr-sonde: to the window at ${mhz(hz)} MHz"))
            }
            "scan" -> {
                val peaks = o.optJSONArray("peaks")
                val list = (0 until (peaks?.length() ?: 0)).mapNotNull { peaks?.optJSONObject(it) }
                    .joinToString(", ") { String.format(Locale.US, "%s (%.0f dB)", mhz(it.optLong("freq_hz")), it.optDouble("snr_db")) }
                val window = mhz(o.optLong("window_hz"))
                val out = mutableListOf<Out>(Log("kr-sonde: window $window MHz, " + if (list.isEmpty()) "no peaks" else "peaks $list"))
                if (o.optInt("channels") == 0) out += Status("scanning $window MHz" + if (list.isEmpty()) "" else ", peaks $list")
                out
            }
            "detect" -> {
                val f = mhz(o.optLong("freq_hz"))
                val type = if (o.isNull("type")) null else o.optString("type")
                val decoder = if (o.isNull("decoder")) null else o.optString("decoder")
                when {
                    type == null -> listOf(Log("kr-sonde: no radiosonde at $f MHz"))
                    decoder == null -> listOf(Log("kr-sonde: a $type at $f MHz, which the app does not decode"), Status("a $type at $f MHz: not decoded"))
                    else -> listOf(Log("kr-sonde: a $type at $f MHz, decoding with $decoder"), Status("$type at $f MHz, decoding"))
                }
            }
            "lost" -> {
                val text = "lost the ${o.optString("type")} at ${mhz(o.optLong("freq_hz"))} MHz: ${o.optString("reason")}"
                listOf(Log("kr-sonde: $text (${o.optLong("frames")} frames)"), Status(text))
            }
            "error" -> listOf(Problem("kr-sonde: ${o.optString("message")}"), Status("error: ${o.optString("message")}"))
            else -> listOf(Log("kr-sonde: $line"))
        }
    }

    private fun frame(o: JSONObject): List<Out> {
        val d = o.optJSONObject("json") ?: return emptyList()
        var serial = d.optString("id").trim()
        // dfm09mod writes DFM-xxxxxxxx until the serial, sent a piece a frame, is whole
        if (serial.isEmpty() || serial.contains("xxxx", ignoreCase = true)) {
            return listOf(Log("kr-sonde: a ${o.optString("type")} frame without its serial yet"))
        }
        val type = o.optString("type")
        val freq = o.optLong("freq_hz")
        // the contract's range: a window of the card's centres (RtlModes.SONDE_CENTRES) and its
        // usable half width, or a frequency the card's more options (--windows, --channel) give
        // outside it, which the contract does not allow. A Problem, not a Log: else the card
        // would say "decoding" while nothing reaches Kismet, and not why (RtlSource keeps its
        // warning line, and Kismet's messages once a minute at most, the same text each frame)
        if (freq !in FREQ_HZ) {
            return listOf(Problem("kr-sonde: $type frames at ${mhz(freq)} MHz are outside the ${mhz(FREQ_HZ.first)}-${mhz(FREQ_HZ.last)} MHz the RADIOSONDE contract allows: not sent to Kismet"))
        }
        val datetime = d.optString("datetime").trim().takeIf { validDatetime(it) }
        // An iMet-4 sends no serial (imet4iq names every one "iMet"): one is made of its
        // switch-on time and frequency (see the class)
        val derived = serial == "iMet"
        if (derived) {
            val gps = d.optString("ref_datetime").trim().equals("GPS", ignoreCase = true)
            serial = imetSerial(freq, datetime, if (d.has("frame")) d.optLong("frame") else null, gps)
        }
        val r = JSONObject()
        r.put("serial", serial)
        if (derived) r.put("serial_derived", true)
        r.put("type", type)
        d.optString("subtype").trim().takeIf { it.isNotEmpty() }?.let { r.put("subtype", it) }
        r.put("decoder", o.optString("decoder"))
        r.put("freq_hz", freq)
        num(o, "snr_db")?.let { r.put("snr_db", it) }
        if (d.has("frame")) r.put("frame", d.optLong("frame"))
        val lat = num(d, "lat")
        val lon = num(d, "lon")
        val fix = noFix(d, lat, lon)
        // A date of 0000-00-00 (no GPS yet, or an encrypted RS41) is no date, nor an M10's
        // placeholder while it has no fix
        if (datetime != null && fix != NoFix.M10) {
            r.put("datetime", datetime)
            d.optString("ref_datetime").trim().takeIf { it.isNotEmpty() }?.let { r.put("datetime_ref", it) }
        }
        if (fix == null) {
            if (lat != null && lon != null) {
                r.put("lat", lat)
                r.put("lon", lon)
            }
            num(d, "alt")?.let { r.put("alt_m", it) }
            d.optString("ref_position").trim().takeIf { it.isNotEmpty() }?.let { r.put("position_ref", it) }
            num(d, "vel_h")?.let { r.put("vel_h_ms", it) }
            num(d, "vel_v")?.let { r.put("vel_v_ms", it) }
            num(d, "heading")?.takeIf { it in 0.0..360.0 }?.let { r.put("heading_deg", it) }
            if (d.has("sats")) d.optInt("sats", -1).takeIf { it >= 0 }?.let { r.put("sats", it) }
        }
        num(d, "temp")?.takeIf { it > -273.0 && it < 100.0 }?.let { r.put("temp_c", it) }
        num(d, "humidity")?.takeIf { it >= 0.0 && it <= 110.0 }?.let { r.put("humidity_pct", it) }
        num(d, "pressure")?.takeIf { it > 0.0 && it < 1200.0 }?.let { r.put("pressure_hpa", it) }
        num(d, "batt")?.takeIf { it > 0.0 }?.let { r.put("batt_v", it) }
        if (d.has("bt")) d.optInt("bt", -1).takeIf { it in 0 until 65535 }?.let { r.put("burst_timer_s", it) }
        if (d.has("encrypted")) r.put("encrypted", d.optBoolean("encrypted"))
        if (d.has("tx_frequency")) d.optInt("tx_frequency").takeIf { it > 0 }?.let { r.put("tx_freq_khz", it) }

        val out = mutableListOf<Out>(Record(JSON_TYPE, r.toString()))
        if (rfsensor) out += Record(RFSENSOR_TYPE, rfsensorRecord(r).toString())
        lastSonde = "last: $type $serial at ${mhz(freq)} MHz" +
            (if (d.has("frame")) ", frame ${d.optLong("frame")}" else "") +
            (r.optDouble("alt_m").takeIf { !it.isNaN() }?.let { String.format(Locale.US, ", %.0f m", it) } ?: "")
        return out
    }

    /** An iMet-4's name. [gps]: its time is in the GPS time scale, which the switch-on time, in UTC, leaves. */
    private fun imetSerial(freq: Long, datetime: String?, frame: Long?, gps: Boolean): String =
        imets.serial(freq, powerOn(datetime, frame, now(), if (gps) GPS_UTC_S else 0L))

    /** How a frame shows it has no GPS fix, if it does */
    enum class NoFix {
        /** An encrypted RS41-SGM: its GPS blocks are encrypted, and rs41mod prints zeros */
        ENCRYPTED,
        /** 0, 0, or out of range */
        POSITION,
        /** An M10 with no satellites: 90 N, 0 E, 150 m, and a placeholder date */
        M10,
        /** An iMet-4 with no satellites: whatever the GPS packet holds */
        IMET4,
    }

    /**
     * The iMet-4s heard, and their names: their switch-on times (epoch s) and last frequencies.
     * The app keeps one for its whole run ([app]), which every adapter shares. Thread-safe.
     */
    class ImetNames {
        private class Imet(val serial: String, val powerOn: Long?, var freq: Long)
        private val imets = ArrayDeque<Imet>()

        /**
         * The name of the iMet-4 heard before with this switch-on time (within 2 s) and frequency
         * (within 100 kHz of its last), or a new one; [powerOn] null: none known, by its frequency
         * to the kHz alone (within 10 kHz).
         */
        @Synchronized
        fun serial(freq: Long, powerOn: Long?): String {
            val known = imets.firstOrNull { m ->
                if (m.powerOn != null && powerOn != null) abs(m.powerOn - powerOn) <= 2 && abs(m.freq - freq) <= 100_000
                else m.powerOn == null && powerOn == null && abs(m.freq - freq) <= 10_000
            }
            if (known != null) {
                known.freq = freq  // it drifts, and each detection measures it anew
                return known.serial
            }
            val mhz = String.format(Locale.US, "%.1f", Math.round(freq / 100_000.0) / 10.0)
            val serial = if (powerOn != null) {
                "IMET4-$mhz-" + POWER_ON.format(Instant.ofEpochSecond(powerOn))
            } else {
                "IMET4-" + (freq + 500) / 1000  // no time to tell it by: its frequency to the kHz
            }
            imets.addLast(Imet(serial, powerOn, freq))
            while (imets.size > 32) imets.removeFirst()
            return serial
        }

        companion object {
            /** The app's own, for its whole run: every source's adapter, every connection to Kismet */
            val app = ImetNames()
        }
    }

    companion object {
        /**
         * A record's freq_hz, as the RADIOSONDE contract gives it: the window centres the card
         * takes (395-411 MHz) and the widest usable half width (half of 3.2 MS/s), rounded out
         */
        val FREQ_HZ: LongRange = 393_000_000L..413_000_000L

        /**
         * Why the frame [d] has no GPS fix, or null when it has one ([lat], [lon]: its position).
         * Each decoder shows it its own way; sats 0 alone is no rule, as rs41mod leaves numSV out
         * on newer RS41 firmware (rs41mod.c: a TODO), whose fixes are real.
         */
        fun noFix(d: JSONObject, lat: Double?, lon: Double?): NoFix? {
            if (d.has("encrypted") && d.optBoolean("encrypted")) return NoFix.ENCRYPTED
            if (lat != null && lon != null && (lat !in -90.0..90.0 || lon !in -180.0..180.0 || (lat == 0.0 && lon == 0.0))) return NoFix.POSITION
            val sats = if (d.has("sats") && !d.isNull("sats")) d.optInt("sats", -1) else null
            return when (d.optString("type").trim()) {
                // m10m20mod: the GPS's empty position is 0x40000000 = 90 degrees (m10m20mod.c B60B60)
                "M10" -> if (sats == 0 || (lat == 90.0 && lon == 0.0)) NoFix.M10 else null
                "IMET" -> if (sats == 0) NoFix.IMET4 else null
                else -> null
            }
        }

        const val JSON_TYPE = "RADIOSONDE"
        const val RFSENSOR_TYPE = "RTL433"

        /**
         * GPS time less UTC, in seconds: the leap seconds since 1980, 18 since 2017-01-01 (as
         * m10m20mod.c says of the offset an M10 sends; the iMet-4 sends none). No leap second has
         * been added since; should one be, this changes with it.
         */
        const val GPS_UTC_S = 18L

        internal val POWER_ON: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyyMMdd'T'HHmmss'Z'", Locale.US).withZone(ZoneOffset.UTC)
        private val FULL_DATETIME = Regex("^(\\d{4})-(\\d{2})-(\\d{2})T(\\d{2}):(\\d{2}):(\\d{2})(\\.\\d+)?Z$")
        private val TIME_OF_DAY = Regex("^(\\d{2}):(\\d{2}):(\\d{2})(\\.\\d+)?Z$")

        /**
         * A decoder's datetime that is a real one: a date from 2000 on that is on the calendar
         * (second 60 for a leap second), or a time of day (iMet-4, iMet-54); not rs41mod's 0000-00-00T00:00:00.000Z of a frame without GPS.
         */
        fun validDatetime(text: String): Boolean {
            FULL_DATETIME.matchEntire(text)?.let { m ->
                val v = m.groupValues.drop(1).take(6).map { it.toInt() }
                if (!(v[0] >= 2000 && v[1] in 1..12 && v[2] in 1..31 && v[3] < 24 && v[4] < 60 && v[5] < 61)) return false
                // a date on the calendar: not a 30 February or a 31 April, which a miscorrected
                // frame's date fields can give (dfm09mod and m10m20mod print them as decoded)
                return try {
                    LocalDate.of(v[0], v[1], v[2])
                    true
                } catch (_: java.time.DateTimeException) {
                    false
                }
            }
            TIME_OF_DAY.matchEntire(text)?.let { m ->
                val v = m.groupValues.drop(1).take(3).map { it.toInt() }
                return v[0] < 24 && v[1] < 60 && v[2] < 61
            }
            return false
        }

        /**
         * When a sonde was switched on, epoch seconds in UTC: its time, less [aheadS] (how far the
         * time's scale runs ahead of UTC: [GPS_UTC_S] for GPS time), less its frame count (one
         * frame a second from power-on). A time of day is put in UTC first, then takes its date
         * from [nowMs], the phone's clock (UTC): the last such moment not more than an hour ahead
         * of it, so one within (now - 23 h, now + 1 h]. Either side of midnight: a GPS time past
         * 00:00 while the phone, 18 s behind it, is not, is the next day's; a time before
         * midnight while the phone is past it, the day before's. Null without both.
         */
        fun powerOn(datetime: String?, frame: Long?, nowMs: Long, aheadS: Long = 0L): Long? {
            if (datetime == null || frame == null || frame < 0) return null
            FULL_DATETIME.matchEntire(datetime)?.let { m ->
                val v = m.groupValues.drop(1).take(6).map { it.toInt() }
                val t = try {
                    LocalDateTime.of(v[0], v[1], v[2], v[3], v[4], v[5].coerceAtMost(59)).toEpochSecond(ZoneOffset.UTC)
                } catch (_: java.time.DateTimeException) {
                    return null  // a 31 February
                }
                return t - aheadS - frame
            }
            val m = TIME_OF_DAY.matchEntire(datetime) ?: return null
            val v = m.groupValues.drop(1).take(3).map { it.toInt() }
            val nowS = Math.floorDiv(nowMs, 1000L)
            val today = LocalDate.ofEpochDay(Math.floorDiv(nowS, 86_400L)).atStartOfDay().toEpochSecond(ZoneOffset.UTC)
            val utc = Math.floorMod(v[0] * 3600L + v[1] * 60L + v[2].coerceAtMost(59) - aheadS, 86_400L)
            var t = today + utc
            if (t > nowS + 3600) {
                t -= 86_400  // yesterday's: the phone is past midnight already
            } else if (t <= nowS + 3600 - 86_400) {
                t += 86_400  // tomorrow's: the sonde is past midnight, the phone not yet
            }
            return t - frame
        }

        /** Every field of the RADIOSONDE contract */
        val FIELDS: Set<String> = setOf(
            "serial", "serial_derived", "type", "subtype", "decoder", "freq_hz", "snr_db", "frame", "datetime", "datetime_ref",
            "lat", "lon", "alt_m", "position_ref", "vel_h_ms", "vel_v_ms", "heading_deg", "temp_c", "humidity_pct",
            "pressure_hpa", "sats", "batt_v", "burst_timer_s", "encrypted", "tx_freq_khz",
        )

        /**
         * The interim rtl_433 form for Kismet's RFSENSOR phy: one device a model and id, its
         * frequency in MHz, temperature and humidity; no speed or direction (which would make
         * it a weather station there), no position (RFSENSOR places it at the receiver).
         */
        fun rfsensorRecord(r: JSONObject): JSONObject {
            val o = JSONObject().put("model", r.optString("type")).put("id", r.optString("serial"))
            o.put("freq", r.optLong("freq_hz") / 1e6)
            if (r.has("temp_c")) o.put("temperature_C", r.optDouble("temp_c"))
            if (r.has("humidity_pct")) o.put("humidity", r.optDouble("humidity_pct").roundToInt())
            return o
        }

        /** A decoder's printf of a value it lacks can give nan or inf, which JSON has not: as null */
        private val NOT_A_NUMBER = Regex(":\\s*-?(nan|inf)\\b", RegexOption.IGNORE_CASE)

        private fun parse(line: String): JSONObject? {
            if (!line.trimStart().startsWith("{")) return null
            return try {
                JSONObject(line)
            } catch (_: JSONException) {
                try {
                    JSONObject(line.replace(NOT_A_NUMBER, ": null"))
                } catch (_: JSONException) {
                    null
                }
            }
        }

        /** A finite number under [key], else null */
        private fun num(o: JSONObject, key: String): Double? {
            if (!o.has(key) || o.isNull(key)) return null
            val v = o.optDouble(key)
            return if (v.isNaN() || v.isInfinite()) null else v
        }

        fun mhz(hz: Long): String = String.format(Locale.US, "%.3f", hz / 1e6)
    }
}
