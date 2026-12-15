package io.github.oshrialmog.kismetremote.source

import org.json.JSONException
import org.json.JSONObject

/**
 * The UAT decoder's records (native/uat.c) as Kismet gets them: JSON records of type "uat978" on
 * the dongle's rtladsb source, which this project's ADS-B extension (kismet/phy_adsb_ext.cc)
 * turns into aircraft. The native side writes them in the contract's form (the app's docs: the uat978 JSON
 * contract); here each is checked to hold to it, and to carry nothing else: identifiers,
 * positions and the aircraft's state, no free text, nothing of the uplink. The check is of each
 * field's name, JSON type, values or range, and of the rules that tie fields to the address
 * qualifier and the MOPS version; native/test/check.py checks the decoder's output by the same
 * contract, and more of its rules.
 */
object UatAdapter {
    const val JSON_TYPE = "uat978"

    private sealed interface Spec
    private data class Whole(val min: Long, val max: Long) : Spec
    private data class Real(val min: Double, val max: Double) : Spec
    private data class OneOf(val values: Set<String>) : Spec
    private data class Text(val pattern: Regex) : Spec
    private object Flag : Spec

    val QUALIFIERS = listOf("adsb_icao", "adsb_other", "tisb_icao", "tisb_trackfile", "vehicle", "fixed_beacon", "adsr_other", "reserved")
    private val RELAYS = listOf("none", "none", "tisb_or_adsr", "tisb", "none", "none", "adsr", "none")
    private val ALTITUDE = Whole(-1000, 101_350)

    /** Every field the contract has, with its JSON type and its values or range */
    private val SPECS: Map<String, Spec> = linkedMapOf(
        "address" to Text(Regex("^[0-9a-f]{6}$")),
        "address_qualifier" to Whole(0, 7),
        "address_type" to OneOf(QUALIFIERS.toSet()),
        "icao" to Flag,
        "relay" to OneOf(RELAYS.toSet()),
        "payload_type" to Whole(0, 31),
        "freq_khz" to Whole(978_000, 978_000),
        "rs_errors" to Whole(0, 7),
        "lat" to Real(-90.0, 90.0),
        "lon" to Real(-180.0, 180.0),
        "nic" to Whole(0, 15),
        "alt_baro_ft" to ALTITUDE,
        "alt_geo_ft" to ALTITUDE,
        "airground" to OneOf(setOf("airborne_subsonic", "airborne_supersonic", "ground", "reserved")),
        "ns_vel_kt" to Whole(-4088, 4088),
        "ew_vel_kt" to Whole(-4088, 4088),
        "gs_kt" to Whole(0, 5782),
        "track_deg" to Whole(0, 359),
        "heading_deg" to Whole(0, 359),
        "heading_ref" to OneOf(setOf("magnetic", "true")),
        "vert_rate_fpm" to Whole(-32_640, 32_640),
        "vert_rate_src" to OneOf(setOf("baro", "geo")),
        "length_m" to Real(15.0, 85.0),
        "width_m" to Real(23.0, 90.0),
        "position_offset" to Flag,
        "tisb_site_id" to Whole(0, 15),
        "utc_coupled" to Flag,
        "emitter_category" to Whole(0, 39),
        "emitter_category_code" to Text(Regex("^[A-D][0-7]$")),
        "callsign" to Text(Regex("^[0-9A-Z ]{0,7}[0-9A-Z]$")),  // the identification alphabet: no '.', no trailing space, not padding only (2026-11-24)
        "squawk" to Text(Regex("^[0-7]{4}$")),
        "emergency" to Whole(0, 7),
        "uat_version" to Whole(0, 7),
        "sil" to Whole(0, 3),
        "transmit_mso" to Whole(0, 63),
        "nac_p" to Whole(0, 15),
        "nac_v" to Whole(0, 7),
        "nic_baro" to Whole(0, 1),
        "cdti" to Flag,
        "uat_in" to Flag,
        "es_in" to Flag,
        "acas" to Flag,
        "acas_ra_active" to Flag,
        "ident" to Flag,
        "atc_services" to Flag,
        "ms_heading_ref" to OneOf(setOf("magnetic", "true")),
        "alt_secondary_baro_ft" to ALTITUDE,
        "alt_secondary_geo_ft" to ALTITUDE,
    )

    /** Every field the contract has */
    val FIELDS: Set<String> = SPECS.keys

    /** Those every record has, as the contract says (and native/test/check.py checks) */
    val REQUIRED: Set<String> = setOf("address", "address_qualifier", "address_type", "icao", "relay", "payload_type", "freq_khz", "rs_errors")

    /** The mode-status flags of DO-282A (MOPS versions 0 and 1) and of DO-282B (2 and later) */
    private val V1_FLAGS = setOf("cdti", "ms_heading_ref")
    private val V2_FLAGS = setOf("uat_in", "es_in")

    /** A record as it goes to Kismet: the line itself, when it holds to the contract; else null. */
    fun record(line: String): String? = if (problem(line) == null) line else null

    /** Why a line is not a record the contract allows, for the log; null for one it allows. */
    fun problem(line: String): String? {
        val o = parse(line) ?: return "not a JSON object"
        REQUIRED.firstOrNull { !o.has(it) }?.let { return "it lacks $it" }
        for (k in o.keys()) {
            val spec = SPECS[k] ?: return "a field outside the contract: $k"
            val v = o.get(k)
            val ok = when (spec) {
                // a whole number as the JSON parser gives one (Android's: Integer or Long), not a decimal
                is Whole -> (v is Int || v is Long || v is java.math.BigInteger) && (v as Number).toLong() in spec.min..spec.max
                is Real -> v is Number && v.toDouble() in spec.min..spec.max
                is OneOf -> v is String && v in spec.values
                is Text -> v is String && spec.pattern.matches(v)
                Flag -> v is Boolean
            }
            if (!ok) return "$k is $v, which the contract does not allow"
        }
        val q = o.getInt("address_qualifier")
        if (o.getString("address_type") != QUALIFIERS[q] || o.getString("relay") != RELAYS[q] || o.getBoolean("icao") != (q == 0 || q == 2)) {
            return "address_type, relay or icao do not follow the address qualifier $q"
        }
        // the site ID of a target a ground station relays; the UTC flag of the others; neither for 7
        if (o.has("tisb_site_id") && q !in setOf(2, 3, 6)) return "tisb_site_id for the address qualifier $q"
        if (o.has("utc_coupled") && q !in setOf(0, 1, 4, 5)) return "utc_coupled for the address qualifier $q"
        if (o.has("uat_version")) {
            val v1 = o.getInt("uat_version") <= 1
            (if (v1) V2_FLAGS else V1_FLAGS).firstOrNull { o.has(it) }?.let { return "$it in a frame of MOPS version ${o.getInt("uat_version")}" }
        } else {
            (V1_FLAGS + V2_FLAGS).firstOrNull { o.has(it) }?.let { return "$it without a mode status" }
        }
        return null
    }

    /** "last: UAT a66ef1 N12345, TIS-B", for the card; null for a line that is not a record. */
    fun summary(line: String): String? {
        val o = parse(line) ?: return null
        val address = o.optString("address").ifEmpty { return null }
        val callsign = o.optString("callsign").trim()
        val via = when (o.optString("relay")) {
            "tisb" -> ", TIS-B"
            "adsr" -> ", ADS-R"
            "tisb_or_adsr" -> ", TIS-B/ADS-R"
            else -> ""
        }
        return "last: UAT $address" + (if (callsign.isNotEmpty()) " $callsign" else "") + via
    }

    private fun parse(line: String): JSONObject? = try {
        if (line.trimStart().startsWith("{")) JSONObject(line) else null
    } catch (_: JSONException) {
        null
    }
}
