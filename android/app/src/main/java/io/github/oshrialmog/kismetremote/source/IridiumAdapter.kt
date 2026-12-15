package io.github.oshrialmog.kismetremote.source

import org.json.JSONException
import org.json.JSONObject
import java.util.Locale
import kotlin.math.roundToLong

/**
 * iridium-sniffer's lines (its --kr-json output, native/patches/iridium-sniffer-kr.patch) as
 * Kismet's records, on the dongle's rtladsb source (the app's docs: the Iridium JSON contract):
 *
 * - **"satcom"**: an aircraft's ACARS block heard over Iridium, for this project's ADS-B extension: the
 *   aircraft's registration, the flight (from the aircraft only), the label, mode and block id,
 *   its direction, frequency and level. Never the message text, its number or acknowledgement:
 *   the decoder does not print them, and this adapter builds each record from the contract's
 *   fields alone.
 * - **"iridium_sat"**: a satellite and its beam, from the ring alerts (IRA) and broadcasts (IBC),
 *   with the satellite's own position when a ring alert gives it, at most one record for a
 *   satellite and beam every [satEveryMs], with the count of its frames since the last. Never
 *   a ring alert's pages (TMSI, MSC): the decoder does not print them.
 * - **"iridium_activity"**: every [intervalMs], the counts and levels of the bursts heard, by
 *   direction, and of what was decoded: no content, no frequency or time of any one burst. The
 *   levels are each direction's mean and its strongest burst's (a single handset's or aircraft's
 *   burst; with one burst in the interval, the mean is that burst's level too).
 *
 * Everything else iridium-sniffer could print is never sent, nor kept in the log: a line that is
 * not one of its kinds above, or not JSON, is dropped and counted ([ignored]), and the log says
 * only how long it was. A line of a known kind whose fields are outside the contract is refused
 * ([refused]) and said why, once a minute at most. A frame heard outside the Iridium band (a centre
 * near the band's edge hears beyond it: another L-band transmitter, a spur) is no fault of the
 * decoder's and no Iridium frame to send: it is dropped, counted ([outOfBand]) and only logged.
 * An ACARS flight field left blank, or that is no flight number, is left out of its record, which
 * still goes. Voice (VOC), pager messages (IMS/MSG), SBD
 * payloads, TMSIs and handset positions are not in the decoder's output to begin with
 * (iridium-sniffer --kr-json refuses every output that has them), and could not pass here if they
 * were.
 *
 * Nothing leaves the phone but to the user's own Kismet: no aggregator (airframes.io, acarshub).
 *
 * The output is [SondeAdapter.Out], as the radiosondes' (RtlSource shows them the same way):
 * [SondeAdapter.Record] for Kismet, [SondeAdapter.Status] for the card, [SondeAdapter.Log],
 * [SondeAdapter.Problem] for the card's warning line and Kismet's messages.
 */
class IridiumAdapter(
    /** How often an "iridium_activity" record goes to Kismet, ms */
    private val intervalMs: Long = 60_000,
    /** At most one "iridium_sat" record for a satellite, beam and kind of frame in this long, ms */
    private val satEveryMs: Long = 10_000,
    private val now: () -> Long = System::currentTimeMillis,
) {
    /** Lines dropped: not JSON, or not one of the decoder's kinds */
    @Volatile var ignored = 0L; private set

    /** Lines of a known kind with a field outside the contract: not sent */
    @Volatile var refused = 0L; private set

    /** Frames at a frequency outside the Iridium band ([BAND_HZ]): not sent, and no fault */
    @Volatile var outOfBand = 0L; private set

    /** "last: ..." of what was last sent, for the card */
    @Volatile var last: String? = null; private set

    private var intervalStart = -1L
    private val act = Activity()
    /** Per satellite, beam and kind: when its record last went, and its frames since */
    private val sats = HashMap<String, SatState>()
    private var lastRefusalAt = -1L
    private var lastIgnoredAt = -1L
    private var lastOutOfBandAt = -1L
    /** The decoder's centre and rate, from its start line: the band the activity covers */
    private var centerKhz = 0L
    private var spanKhz = 0L

    private class SatState(var sentAt: Long, var frames: Int, var last: JSONObject?)

    private class Activity {
        var dl = 0L
        var ul = 0L
        var other = 0L
        var ulMax = Double.NEGATIVE_INFINITY
        var ulSum = 0.0
        var dlMax = Double.NEGATIVE_INFINITY
        var ira = 0L
        var ibc = 0L
        var acars = 0L
        val satIds = HashSet<Int>()

        fun clear() {
            dl = 0; ul = 0; other = 0
            ulMax = Double.NEGATIVE_INFINITY; ulSum = 0.0; dlMax = Double.NEGATIVE_INFINITY
            ira = 0; ibc = 0; acars = 0
            satIds.clear()
        }
    }

    @Synchronized
    fun adapt(line: String): List<SondeAdapter.Out> {
        val t = now()
        if (intervalStart < 0) intervalStart = t
        val out = mutableListOf<SondeAdapter.Out>()
        val o = parse(line)
        val kind = o?.opt("kr") as? String
        when {
            o == null || kind == null -> ignore(out, t, if (line.isBlank()) null else "a line that is not iridium-sniffer's JSON (${line.length} characters)")
            kind == "start" -> start(o, out)
            kind == "burst" -> burst(o, out, t)
            kind == "ira" || kind == "ibc" -> sat(kind, o, out, t)
            kind == "acars" -> acars(o, out, t)
            kind == "stats" -> stats(o, out)
            // anything else (a voice frame, a page, a payload, a raw frame): never kept
            else -> ignore(out, t, "a line of a kind the app does not keep (${if (KIND.matches(kind)) kind else "?"})")
        }
        if (t - intervalStart >= intervalMs) out += activity(t)
        return out
    }

    /**
     * What is pending, at the end of a run or a test: the satellites' frames not yet sent, and
     * the activity of the interval so far (when it has anything).
     */
    @Synchronized
    fun flush(): List<SondeAdapter.Out> {
        val t = now()
        val out = mutableListOf<SondeAdapter.Out>()
        for ((_, s) in sats) {
            val l = s.last ?: continue
            if (s.frames > 0) send(out, SAT_TYPE, satRecord(l, s.frames))
            s.frames = 0
            s.sentAt = t
        }
        if (act.dl + act.ul + act.other + act.ira + act.ibc + act.acars > 0) out += activity(t)
        return out
    }

    private fun ignore(out: MutableList<SondeAdapter.Out>, t: Long, why: String?) {
        if (why == null) return
        ignored++
        // its length only, never its text: it could hold what the app must not keep
        if (lastIgnoredAt < 0 || t - lastIgnoredAt >= 60_000) {
            lastIgnoredAt = t
            out += SondeAdapter.Log("iridium-sniffer: $why, dropped ($ignored so far)")
        }
    }

    private fun refuse(out: MutableList<SondeAdapter.Out>, t: Long, kind: String, why: String) {
        refused++
        if (lastRefusalAt < 0 || t - lastRefusalAt >= 60_000) {
            lastRefusalAt = t
            out += SondeAdapter.Problem("$refused Iridium record${if (refused == 1L) "" else "s"} not sent (outside the contract): a $kind line whose $why")
        }
    }

    /** A [kind] frame at [hz], outside the band: dropped and counted, logged once a minute at most */
    private fun outside(out: MutableList<SondeAdapter.Out>, t: Long, kind: String, hz: Double) {
        outOfBand++
        if (lastOutOfBandAt < 0 || t - lastOutOfBandAt >= 60_000) {
            lastOutOfBandAt = t
            out += SondeAdapter.Log(String.format(Locale.US, "iridium-sniffer: a %s at %.3f MHz, outside the Iridium band, dropped (%d so far)", kind, hz / 1e6, outOfBand))
        }
    }

    private fun start(o: JSONObject, out: MutableList<SondeAdapter.Out>) {
        val c = whole(o, "center_hz")
        val r = whole(o, "rate")
        if (c != null && r != null && c in 1_000_000_000L..2_000_000_000L && r in 1_000_000L..20_000_000L) {
            centerKhz = (c / 1000.0).roundToLong()
            spanKhz = (r / 1000.0).roundToLong()
            out += SondeAdapter.Status(String.format(Locale.US, "listening at %.3f MHz +-%.1f MHz", c / 1e6, r / 2e6))
        }
        out += SondeAdapter.Log("iridium-sniffer started" + if (c != null) String.format(Locale.US, " at %.3f MHz", c / 1e6) else "")
    }

    private fun burst(o: JSONObject, out: MutableList<SondeAdapter.Out>, t: Long) {
        val dir = o.opt("dir") as? String
        val level = real(o, "mag_db")
        val f = real(o, "freq_hz")
        when {
            dir !in DIRECTIONS -> refuse(out, t, "burst", "dir is not dl, ul or un")
            level == null || level !in LEVELS -> refuse(out, t, "burst", "mag_db is not a level in dB")
            f == null -> refuse(out, t, "burst", "freq_hz is not a frequency")
            f !in BAND_HZ -> outside(out, t, "burst", f)
            dir == "dl" -> {
                act.dl++
                if (level > act.dlMax) act.dlMax = level
            }
            dir == "ul" -> {
                act.ul++
                act.ulSum += level
                if (level > act.ulMax) act.ulMax = level
            }
            else -> act.other++
        }
    }

    private fun sat(kind: String, o: JSONObject, out: MutableList<SondeAdapter.Out>, t: Long) {
        val sat = whole(o, "sat")
        val beam = whole(o, "beam")
        val f = real(o, "freq_hz")
        val level = real(o, "mag_db")
        val why = when {
            sat == null || sat !in 0L..127L -> "sat is not 0-127"
            beam == null || beam !in 1L..48L -> "beam is not 1-48"
            f == null -> "freq_hz is not a frequency"
            level == null || level !in LEVELS -> "mag_db is not a level in dB"
            else -> null
        }
        if (why != null) return refuse(out, t, kind, why)
        if (f!! !in BAND_HZ) return outside(out, t, kind.uppercase(Locale.US), f)
        val r = JSONObject()
            .put("sat_id", sat!!.toInt())
            .put("beam_id", beam!!.toInt())
            .put("source", kind)
            .put("freq_khz", (f / 1000.0).roundToLong())
            .put("level_db", round2(level!!))
        if (kind == "ira") {
            // the satellite's own position, which a ring alert gives at its altitude (~780 km); a
            // ring alert's other positions (a beam's centre on the ground) are not sent
            val lat = real(o, "lat")
            val lon = real(o, "lon")
            val alt = whole(o, "alt_km")
            if (lat != null && lon != null && alt != null && lat in -90.0..90.0 && lon in -180.0..180.0 && alt in SAT_ALT_KM) {
                r.put("lat", round2(lat)).put("lon", round2(lon)).put("alt_km", alt.toInt())
            }
            act.ira++
        } else {
            act.ibc++
        }
        act.satIds += sat.toInt()
        val key = "$kind/$sat/$beam"
        val s = sats.getOrPut(key) { SatState(-1L, 0, null) }
        s.frames++
        s.last = r
        if (s.sentAt < 0 || t - s.sentAt >= satEveryMs) {
            send(out, SAT_TYPE, satRecord(r, s.frames))
            s.frames = 0
            s.sentAt = t
            last = "last: satellite $sat beam $beam (${kind.uppercase(Locale.US)})"
        }
    }

    private fun satRecord(r: JSONObject, frames: Int): String = JSONObject(r.toString()).put("frames", frames).toString()

    private fun acars(o: JSONObject, out: MutableList<SondeAdapter.Out>, t: Long) {
        val dir = o.opt("dir") as? String
        val reg = (o.opt("reg") as? String)?.let { registration(it) }
        val label = o.opt("label") as? String
        val mode = o.opt("mode") as? String
        val blk = o.opt("blk") as? String
        // the aircraft's 6 characters, the spaces it is padded with off; a field left blank, or that
        // is no flight number (lower case, other characters), is left out, and the block still goes
        val flight = (o.opt("flight") as? String)?.trim(' ')?.takeIf { FLIGHT.matches(it) }
        val more = o.opt("more") as? Boolean
        val f = real(o, "freq_hz")
        val level = real(o, "mag_db")
        val why = when {
            dir != "ul" && dir != "dl" -> "dir is not ul or dl"
            reg == null -> "reg is not a registration"
            label == null || !LABEL.matches(label) -> "label is not two characters of ACARS"
            mode == null || !CHAR.matches(mode) -> "mode is not one character"
            o.has("flight") && dir != "ul" -> "flight in a block to the aircraft"
            more == null -> "more is not true or false"
            f == null -> "freq_hz is not a frequency"
            level == null || level !in LEVELS -> "mag_db is not a level in dB"
            else -> null
        }
        if (why != null) return refuse(out, t, "acars", why)
        if (f!! !in BAND_HZ) return outside(out, t, "ACARS block", f)
        val r = JSONObject()
            .put("link", "iridium")
            .put("registration", reg)
            .put("direction", if (dir == "ul") "air_to_ground" else "ground_to_air")
        if (flight != null) r.put("flight", flight)
        r.put("label", label).put("mode", mode)
        // a block id of a character the contract allows; a space (or none) is no block id
        if (blk != null && CHAR.matches(blk)) r.put("block_id", blk)
        r.put("more", more!!).put("freq_khz", (f / 1000.0).roundToLong()).put("level_db", round2(level!!))
        act.acars++
        if (send(out, SATCOM_TYPE, r.toString())) {
            last = "last: ACARS $reg" + (if (flight != null) " $flight" else "") + " label $label"
        }
    }

    private fun stats(o: JSONObject, out: MutableList<SondeAdapter.Out>) {
        val det = whole(o, "detected")
        val ok = whole(o, "ok")
        if (det != null && ok != null) out += SondeAdapter.Log("iridium-sniffer: $det bursts detected, $ok demodulated since its start")
    }

    private fun activity(t: Long): SondeAdapter.Out {
        val seconds = ((t - intervalStart) / 1000.0).roundToLong().coerceAtLeast(1)
        val r = JSONObject()
            .put("interval_s", seconds)
        if (centerKhz > 0) r.put("center_khz", centerKhz).put("span_khz", spanKhz)
        r.put("bursts_dl", act.dl).put("bursts_ul", act.ul).put("bursts_other", act.other)
        if (act.ul > 0) r.put("ul_level_db_max", round2(act.ulMax)).put("ul_level_db_mean", round2(act.ulSum / act.ul))
        if (act.dl > 0) r.put("dl_level_db_max", round2(act.dlMax))
        r.put("ira", act.ira).put("ibc", act.ibc).put("acars", act.acars).put("satellites", act.satIds.size)
        act.clear()
        intervalStart = t
        val json = r.toString()
        return problem(ACTIVITY_TYPE, json)?.let { SondeAdapter.Problem("an Iridium activity record not sent: $it") }
            ?: SondeAdapter.Record(ACTIVITY_TYPE, json)
    }

    /** [json] to Kismet when it holds to the contract; else a Problem. True when it went. */
    private fun send(out: MutableList<SondeAdapter.Out>, type: String, json: String): Boolean {
        val p = problem(type, json)
        if (p != null) {
            refused++
            out += SondeAdapter.Problem("an Iridium $type record not sent: $p")
            return false
        }
        out += SondeAdapter.Record(type, json)
        return true
    }

    companion object {
        const val SATCOM_TYPE = "satcom"
        const val SAT_TYPE = "iridium_sat"
        const val ACTIVITY_TYPE = "iridium_activity"
        val TYPES = setOf(SATCOM_TYPE, SAT_TYPE, ACTIVITY_TYPE)

        /** The Iridium band, 1616-1626.5 MHz, and the largest Doppler shift (+-36 kHz) beyond it, Hz */
        val BAND_HZ = 1_615_964_000.0..1_626_536_000.0
        /** The same in kHz, as the records give it */
        val BAND_KHZ = 1_615_964L..1_626_536L
        /** A burst's level as the decoder gives it (its magnitude, dB) */
        val LEVELS = -200.0..200.0
        /** Where a ring alert's position is the satellite's own: its altitude, km (Iridium flies at ~780) */
        val SAT_ALT_KM = 500L..1500L

        private val DIRECTIONS = setOf("dl", "ul", "un")
        private val KIND = Regex("^[a-z_]{1,16}$")
        /** An ACARS label: two characters, printable ASCII ("_d" is libacars's name of "_" DEL) */
        private val LABEL = Regex("^[!-~]{2}$")
        private val CHAR = Regex("^[!-~]$")
        private val FLIGHT = Regex("^[A-Z0-9]{2,6}$")
        private val REGISTRATION = Regex("^[A-Z0-9][A-Z0-9-]{0,6}$")

        /**
         * The registration of an ACARS block's 7 characters: the dots it is padded with on the
         * left taken off, as libacars and iridium-toolkit do (".N12345" is N12345); null for one
         * that is then not a registration's letters, digits and hyphens.
         */
        fun registration(raw: String): String? {
            val r = raw.trimStart('.').trim(' ')
            return r.takeIf { REGISTRATION.matches(it) }
        }

        private fun parse(line: String): JSONObject? = try {
            if (line.trimStart().startsWith("{")) JSONObject(line) else null
        } catch (_: JSONException) {
            null
        }

        private fun whole(o: JSONObject, k: String): Long? = when (val v = o.opt(k)) {
            is Int -> v.toLong()
            is Long -> v
            else -> null
        }

        private fun real(o: JSONObject, k: String): Double? = (o.opt(k) as? Number)?.toDouble()?.takeIf { it.isFinite() }

        private fun round2(v: Double): Double = Math.round(v * 100.0) / 100.0

        private sealed interface Spec
        private data class Whole(val min: Long, val max: Long) : Spec
        private data class Real(val min: Double, val max: Double) : Spec
        private data class OneOf(val values: Set<String>) : Spec
        private data class Text(val pattern: Regex) : Spec
        private object Flag : Spec

        private val COUNT = Whole(0, Long.MAX_VALUE)

        /** Every field of each record type, with its JSON type and its values or range (the contract) */
        private val SPECS: Map<String, Map<String, Spec>> = mapOf(
            SATCOM_TYPE to linkedMapOf(
                "link" to OneOf(setOf("iridium")),
                "registration" to Text(REGISTRATION),
                "direction" to OneOf(setOf("air_to_ground", "ground_to_air")),
                "flight" to Text(FLIGHT),
                "label" to Text(LABEL),
                "mode" to Text(CHAR),
                "block_id" to Text(CHAR),
                "more" to Flag,
                "freq_khz" to Whole(BAND_KHZ.first, BAND_KHZ.last),
                "level_db" to Real(LEVELS.start, LEVELS.endInclusive),
            ),
            SAT_TYPE to linkedMapOf(
                "sat_id" to Whole(0, 127),
                "beam_id" to Whole(1, 48),
                "source" to OneOf(setOf("ira", "ibc")),
                "frames" to Whole(1, Long.MAX_VALUE),
                "freq_khz" to Whole(BAND_KHZ.first, BAND_KHZ.last),
                "level_db" to Real(LEVELS.start, LEVELS.endInclusive),
                "lat" to Real(-90.0, 90.0),
                "lon" to Real(-180.0, 180.0),
                "alt_km" to Whole(SAT_ALT_KM.first, SAT_ALT_KM.last),
            ),
            ACTIVITY_TYPE to linkedMapOf(
                "interval_s" to Whole(1, 86_400),
                "center_khz" to Whole(1_000_000, 2_000_000),
                "span_khz" to Whole(1_000, 20_000),
                "bursts_dl" to COUNT,
                "bursts_ul" to COUNT,
                "bursts_other" to COUNT,
                "ul_level_db_max" to Real(LEVELS.start, LEVELS.endInclusive),
                "ul_level_db_mean" to Real(LEVELS.start, LEVELS.endInclusive),
                "dl_level_db_max" to Real(LEVELS.start, LEVELS.endInclusive),
                "ira" to COUNT,
                "ibc" to COUNT,
                "acars" to COUNT,
                "satellites" to Whole(0, 128),
            ),
        )

        /** The fields each record has always */
        private val REQUIRED: Map<String, Set<String>> = mapOf(
            SATCOM_TYPE to setOf("link", "registration", "direction", "label", "mode", "more", "freq_khz", "level_db"),
            SAT_TYPE to setOf("sat_id", "beam_id", "source", "frames", "freq_khz", "level_db"),
            ACTIVITY_TYPE to setOf("interval_s", "bursts_dl", "bursts_ul", "bursts_other", "ira", "ibc", "acars", "satellites"),
        )

        /** Every field each record type has (the contract) */
        fun fields(type: String): Set<String> = SPECS[type]?.keys ?: emptySet()

        /** Why [json] is not a record of [type] the contract allows; null when it is. */
        fun problem(type: String, json: String): String? {
            val specs = SPECS[type] ?: return "not a record type of the contract: $type"
            val o = parse(json) ?: return "not a JSON object"
            REQUIRED.getValue(type).firstOrNull { !o.has(it) }?.let { return "it lacks $it" }
            for (k in o.keys()) {
                val spec = specs[k] ?: return "a field outside the contract: $k"
                val v = o.get(k)
                val ok = when (spec) {
                    is Whole -> (v is Int || v is Long) && (v as Number).toLong() in spec.min..spec.max
                    is Real -> v is Number && v.toDouble().isFinite() && v.toDouble() in spec.min..spec.max
                    is OneOf -> v is String && v in spec.values
                    is Text -> v is String && spec.pattern.matches(v)
                    Flag -> v is Boolean
                }
                if (!ok) return "$k is $v, which the contract does not allow"
            }
            when (type) {
                SATCOM_TYPE -> if (o.has("flight") && o.getString("direction") != "air_to_ground") return "a flight in a block to the aircraft"
                SAT_TYPE -> {
                    val pos = listOf("lat", "lon", "alt_km").count { o.has(it) }
                    if (pos != 0 && pos != 3) return "lat, lon and alt_km go together"
                    if (pos == 3 && o.getString("source") != "ira") return "a position from a broadcast (only ring alerts give one)"
                }
                ACTIVITY_TYPE -> {
                    if (o.has("center_khz") != o.has("span_khz")) return "center_khz and span_khz go together"
                    if ((o.has("ul_level_db_max") || o.has("ul_level_db_mean")) != (o.getLong("bursts_ul") > 0)) return "uplink levels without uplink bursts, or bursts without levels"
                    if (o.has("ul_level_db_max") != o.has("ul_level_db_mean")) return "ul_level_db_max and ul_level_db_mean go together"
                    if (o.has("dl_level_db_max") != (o.getLong("bursts_dl") > 0)) return "a downlink level without downlink bursts, or bursts without it"
                }
            }
            return null
        }
    }
}
