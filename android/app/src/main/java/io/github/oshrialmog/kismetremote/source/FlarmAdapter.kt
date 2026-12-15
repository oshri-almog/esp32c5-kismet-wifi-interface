package io.github.oshrialmog.kismetremote.source

import org.json.JSONException
import org.json.JSONObject

/**
 * The FLARM-band decoder's records (native/flarm.c) as Kismet gets them: JSON records on the
 * dongle's rtladsb source, of the type their "protocol" names, "adsl" (ADS-L), "ogn" (OGNTP) or
 * "flarm" (the FLARM clear header: an identity, never a position), which this project's ADS-B
 * extension (kismet/phy_adsb_ext.cc) turns into aircraft. The native side
 * writes them in the contract's form (the app's docs: the FLARM-band JSON contract) and keeps back
 * what may not be sent: NoTrack, FLARM's encrypted payload, OGN's encrypted and non-position
 * packets, ADS-L payloads other than Traffic. Here each record is checked again to hold to the
 * contract and to carry nothing else: each field's name, JSON type and values or range, and the
 * rules that tie fields together (the address type to the ADS-L AMT, no position of a stealth
 * OGN tracker, a position group whole or not at all). native/test/flarm_contract.py checks the
 * decoder's output by the same contract, written again in Python.
 */
object FlarmAdapter {
    private sealed interface Spec
    private data class Whole(val min: Long, val max: Long) : Spec
    private data class Real(val min: Double, val max: Double) : Spec
    private data class OneOf(val values: Set<String>) : Spec
    private object Address : Spec
    private object Flag : Spec

    /** The JSON types, as the records' "protocol" field names them */
    val JSON_TYPES = setOf("flarm", "ogn", "adsl")

    val OGN_AIRCRAFT = listOf(
        "unknown", "glider", "tow_plane", "helicopter", "parachute", "drop_plane", "hang_glider", "paraglider",
        "powered", "jet", "ufo", "balloon", "airship", "uav", "reserved", "static",
    )

    private val ADDRESS = Regex("^[0-9a-f]{6}$")

    private val COMMON: Map<String, Spec> = linkedMapOf(
        "protocol" to OneOf(JSON_TYPES),
        "address" to Address,
        "icao" to Flag,
        "freq_khz" to Whole(863_000, 928_000),  // and 863-870 or 902-928 MHz: checked below
        "level_dbfs" to Real(-120.0, 0.0),
        "snr_db" to Real(-20.0, 80.0),
        "freq_err_khz" to Real(-60.0, 60.0),
    )

    private val SPECS: Map<String, Map<String, Spec>> = mapOf(
        "flarm" to linkedMapOf(
            "address_type" to OneOf(setOf("random", "icao", "flarm", "anonymous")),
            "stealth" to Flag,
        ),
        "ogn" to linkedMapOf(
            "address_type" to OneOf(setOf("random", "icao", "flarm", "ogn")),
            "relay_count" to Whole(0, 3),
            "emergency" to Flag,
            "stealth" to Flag,
            "fec_corrected" to Whole(0, 6),
            "lat" to Real(-90.0, 90.0),
            "lon" to Real(-180.0, 180.0),
            "fix_quality" to Whole(1, 3),
            "fix_3d" to Flag,
            "time_s" to Whole(0, 59),
            "dop" to Real(1.0, 24.6),
            "alt_msl_m" to Whole(0, 61_436),
            "alt_std_m" to Whole(-256, 61_691),
            "gs_ms" to Real(0.0, 383.6),
            "track_deg" to Real(0.0, 359.7),
            "climb_ms" to Real(-95.6, 95.6),
            "turn_dps" to Real(-47.6, 47.6),
            "aircraft_type" to Whole(0, 15),
            "aircraft_type_name" to OneOf(OGN_AIRCRAFT.toSet()),
        ),
        "adsl" to linkedMapOf(
            "address_type" to OneOf(setOf("random", "reserved", "icao", "flarm", "ogn", "fanet", "manufacturer")),
            "amt" to Whole(0, 63),
            "relayed" to Flag,
            "protocol_version" to Whole(0, 1),
            "band" to OneOf(setOf("M", "O-LDR")),
            "time_qs" to Whole(0, 59),
            "flight_state" to OneOf(setOf("undefined", "ground", "airborne", "reserved")),
            "aircraft_category" to Whole(0, 31),
            "emergency" to Whole(0, 7),
            "lat" to Real(-90.0, 90.0),
            "lon" to Real(-180.0, 180.0),
            "gs_ms" to Real(0.0, 238.0),
            "alt_wgs84_m" to Whole(-320, 61_104),
            "vert_rate_ms" to Real(-118.0, 119.0),
            "track_deg" to Real(0.0, 359.3),
            "sil" to Whole(0, 3),
            "sda" to Whole(0, 3),
            "nic" to Whole(0, 15),
            "nac_p" to Whole(0, 7),
            "gva" to Whole(0, 3),
            "nac_v" to Whole(0, 3),
        ),
    )

    /** The fields every record of a type has, beyond the common ones and address_type */
    private val REQUIRED: Map<String, Set<String>> = mapOf(
        "flarm" to setOf("stealth"),
        "ogn" to setOf("relay_count", "emergency", "stealth", "fec_corrected"),
        "adsl" to setOf("amt", "relayed", "protocol_version", "band", "flight_state", "aircraft_category", "emergency", "sil", "sda", "nic", "nac_p", "gva", "nac_v"),
    )

    /** An OGN position: all of these or none */
    private val OGN_POSITION = setOf("lat", "lon", "fix_quality", "fix_3d", "dop", "gs_ms", "track_deg", "aircraft_type", "aircraft_type_name")
    private val OGN_OPTIONAL = setOf("time_s", "alt_msl_m", "alt_std_m", "climb_ms", "turn_dps")

    /** Every field of a type */
    fun fields(type: String): Set<String> = COMMON.keys + (SPECS[type]?.keys ?: emptySet())

    /** ADS-L's address type of an AMT (address mapping table) value */
    fun amtType(amt: Int): String = when {
        amt == 0 -> "random"
        amt <= 4 -> "reserved"
        amt == 5 -> "icao"
        amt == 6 -> "flarm"
        amt == 7 -> "ogn"
        amt == 8 -> "fanet"
        else -> "manufacturer"
    }

    /** The JSON type Kismet gets a record as: its "protocol"; null for a line that is no record. */
    fun jsonType(line: String): String? = parse(line)?.optString("protocol")?.takeIf { it in JSON_TYPES }

    /** A record as it goes to Kismet: the line itself, when it holds to the contract; else null. */
    fun record(line: String): String? = if (problem(line) == null) line else null

    /** Why a line is not a record the contract allows, for the log; null for one it allows. */
    fun problem(line: String): String? {
        flatProblem(line)?.let { return it }
        val o = parse(line) ?: return "not a JSON object"
        val type = o.optString("protocol")
        val specs = SPECS[type] ?: return "no protocol the contract has (flarm, ogn, adsl)"
        val all = COMMON + specs
        (COMMON.keys + "address_type" + REQUIRED.getValue(type)).firstOrNull { !o.has(it) }?.let { return "it lacks $it" }
        for (k in o.keys()) {
            val spec = all[k] ?: return "a field outside the contract: $k"
            val v = o.get(k)
            val ok = when (spec) {
                // a whole number as the JSON parser gives one (Android's: Integer or Long), not a decimal
                is Whole -> (v is Int || v is Long || v is java.math.BigInteger) && (v as Number).toLong() in spec.min..spec.max
                is Real -> v is Number && v.toDouble() in spec.min..spec.max
                is OneOf -> v is String && v in spec.values
                Address -> v is String && ADDRESS.matches(v)
                Flag -> v is Boolean
            }
            if (!ok) return "$k is $v, which the contract does not allow"
        }
        val khz = o.getLong("freq_khz")
        if (khz !in 863_000L..870_000L && khz !in 902_000L..928_000L) return "freq_khz is $khz, outside 863-870 and 902-928 MHz"
        if (o.getBoolean("icao") != (o.getString("address_type") == "icao")) return "icao does not follow address_type"
        if (type == "ogn") {
            val pos = OGN_POSITION.filter { o.has(it) }.toSet()
            if (pos.isNotEmpty() && pos != OGN_POSITION) return "a partial position: it lacks ${(OGN_POSITION - pos).sorted().joinToString(",")}"
            if (pos.isEmpty() && OGN_OPTIONAL.any { o.has(it) }) return "motion without a position"
            if (o.getBoolean("stealth") && pos.isNotEmpty()) return "a position of an aircraft in stealth mode"
            if (o.has("alt_msl_m") && !o.optBoolean("fix_3d")) return "an altitude of a 2D fix"
            if (o.has("alt_std_m") && !o.has("alt_msl_m")) return "alt_std_m without alt_msl_m"
            if (pos.isNotEmpty() && OGN_AIRCRAFT[o.getInt("aircraft_type")] != o.getString("aircraft_type_name")) {
                return "aircraft_type_name does not follow aircraft_type"
            }
        }
        if (type == "adsl") {
            if (amtType(o.getInt("amt")) != o.getString("address_type")) return "address_type does not follow amt"
            if (o.has("lat") != o.has("lon")) return "lat without lon"
            if (o.has("track_deg") && o.optDouble("gs_ms", 0.0) <= 0.0) return "a track without a ground speed"
            val ldr = khz in 869_400L..869_650L
            if ((o.getString("band") == "O-LDR") != ldr) return "band does not follow freq_khz"
        }
        return null
    }

    /** "last: ADS-L f00001 (ICAO), 868.2 MHz", for the card; null for a line that is not a record. */
    fun summary(line: String): String? {
        val o = parse(line) ?: return null
        val address = o.optString("address").ifEmpty { return null }
        val what = when (o.optString("protocol")) {
            "adsl" -> "ADS-L"
            "ogn" -> "OGN"
            "flarm" -> "FLARM"
            else -> return null
        }
        val type = when (val t = o.optString("address_type")) {
            "icao" -> "ICAO"
            "flarm" -> "FLARM ID"
            "ogn" -> "OGN ID"
            "fanet" -> "FANET ID"
            "" -> ""
            else -> t
        }
        val extra = listOfNotNull(
            type.ifEmpty { null },
            if (o.optBoolean("stealth")) "stealth" else null,
            if (!o.has("lat") && o.optString("protocol") != "flarm") "no position" else null,
        )
        return "last: $what $address" + (if (extra.isEmpty()) "" else " (${extra.joinToString(", ")})")
    }

    /**
     * Why [line] is not one flat JSON object of strict JSON (RFC 8259) with each name once: the
     * contract's records are, and the line goes to Kismet as it is. Not left to org.json, which on
     * Android (libcore's) keeps the last of a name given twice and takes unquoted names, '=' and
     * '=>'; the JVM's throws on some of these. Null for such an object.
     */
    fun flatProblem(line: String): String? {
        var i = 0
        val n = line.length
        fun ws() {
            while (i < n && (line[i] == ' ' || line[i] == '\t' || line[i] == '\n' || line[i] == '\r')) i++
        }
        // a string at i, without its quotes; null when there is none
        fun string(): String? {
            if (i >= n || line[i] != '"') return null
            val sb = StringBuilder()
            i++
            while (i < n) {
                val c = line[i++]
                when {
                    c == '"' -> return sb.toString()
                    c < ' ' -> return null
                    c != '\\' -> sb.append(c)
                    i >= n -> return null
                    else -> when (val e = line[i++]) {
                        '"', '\\', '/' -> sb.append(e)
                        'b' -> sb.append('\b')
                        'f' -> sb.append('\u000c')
                        'n' -> sb.append('\n')
                        'r' -> sb.append('\r')
                        't' -> sb.append('\t')
                        'u' -> {
                            if (i + 4 > n || line.substring(i, i + 4).any { Character.digit(it, 16) < 0 }) return null
                            sb.append(line.substring(i, i + 4).toInt(16).toChar())
                            i += 4
                        }
                        else -> return null
                    }
                }
            }
            return null
        }
        ws()
        if (i >= n || line[i] != '{') return "not a JSON object"
        i++
        ws()
        val names = HashSet<String>()
        if (i < n && line[i] == '}') {
            i++
        } else {
            while (true) {
                ws()
                val name = string() ?: return "not strict JSON: a name that is not a string"
                if (!names.add(name)) return "a field twice: $name"
                ws()
                if (i >= n || line[i] != ':') return "not strict JSON: no ':' after $name"
                i++
                ws()
                when {
                    i < n && line[i] == '"' -> string() ?: return "not strict JSON: $name"
                    line.startsWith("true", i) -> i += 4
                    line.startsWith("false", i) -> i += 5
                    line.startsWith("null", i) -> i += 4
                    else -> {
                        val m = NUMBER.find(line, i)?.takeIf { it.range.first == i }
                            ?: return "not strict JSON: $name is no string, number or flag"
                        i = m.range.last + 1
                    }
                }
                ws()
                if (i < n && line[i] == ',') {
                    i++
                    continue
                }
                if (i < n && line[i] == '}') {
                    i++
                    break
                }
                return "not strict JSON: after $name"
            }
        }
        ws()
        return if (i == n) null else "not strict JSON: something after the object"
    }

    private val NUMBER = Regex("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?")

    private fun parse(line: String): JSONObject? = try {
        if (line.trimStart().startsWith("{")) JSONObject(line) else null
    } catch (_: JSONException) {
        null
    }
}
