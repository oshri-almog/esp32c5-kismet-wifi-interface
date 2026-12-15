package io.github.oshrialmog.kismetremote.source

import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.util.Locale

/**
 * What the aircraft datalink adapters ([Vdl2Adapter], [AcarsAdapter]) share: the check of a
 * record against its contract, and the reading of the parts both decoders take from libacars
 * (an ACARS registration, an ADS-C position).
 *
 * The contracts (the app's docs: the vdl2 and acars JSON contracts) carry identifiers, the
 * channel, levels and positions only. An adapter builds each record afresh from those fields of
 * the decoder's line, never by passing the line on: message text, CPDLC, MIAM or any other content
 * the decoders print never reaches Kismet. A record is then checked as UatAdapter checks a uat978
 * record: every field one the contract has, of its JSON type, in its range or charset.
 */
object Datalink {
    sealed interface Spec
    data class Whole(val min: Long, val max: Long) : Spec
    data class Real(val min: Double, val max: Double) : Spec
    data class OneOf(val values: Set<String>) : Spec
    data class Text(val pattern: Regex) : Spec
    object Flag : Spec
    /** A JSON object, checked by its own specs */
    data class Obj(val specs: Map<String, Spec>, val required: Set<String>) : Spec

    /** What an adapter makes of a decoder's line */
    sealed interface Out

    /** A record for Kismet, of [jsonType]; [summary]: the card's "last:" line */
    data class Record(val jsonType: String, val json: String, val summary: String) : Out

    /** A frame with nothing for Kismet (no aircraft in it, say): counted, not an error */
    data class Skipped(val why: String) : Out

    /** A line the adapter cannot make a record of (not the decoder's JSON, or outside the contract): told on the card */
    data class Refused(val why: String) : Out

    /** An ICAO 24-bit address as the contracts write it: 6 lowercase hex digits, not 000000 */
    val ADDRESS = Regex("^(?!000000)[0-9a-f]{6}$")

    /** A registration: an ACARS address without its leading dots, 1-7 of A-Z, 0-9 and '-' */
    val REGISTRATION = Regex("^[A-Z0-9][A-Z0-9-]{0,6}$")

    /** A flight id (downlinks only): 1-6 of A-Z, 0-9, no spaces at either end */
    val FLIGHT = Regex("^[A-Z0-9]{1,6}$")

    /** An ACARS label: two printable ASCII characters ("_d" for an empty acknowledgement) */
    val LABEL = Regex("^[\\x21-\\x7e]{2}$")

    /** An ACARS mode character, block id or technical acknowledgement: one printable character, no space */
    val CHAR = Regex("^[\\x21-\\x7e]$")

    /** A datalink position: where the aircraft said it was, and when ([Real] seconds past the hour for ADS-C) */
    val POSITION: Obj = position(setOf("xid", "adsc"))

    /** A datalink position whose source is one of [sources] (acars: ADS-C alone; an XID is VDL2's) */
    fun position(sources: Set<String>): Obj = Obj(
        linkedMapOf(
            "source" to OneOf(sources),
            "lat" to Real(-90.0, 90.0),
            "lon" to Real(-180.0, 180.0),
            "alt_ft" to Whole(-2_000, 130_000),
            "report_ts_s" to Real(0.0, 3599.875),
            "accuracy_nm" to Real(0.0, 30.0),
        ),
        setOf("source", "lat", "lon", "alt_ft"),
    )

    /**
     * The number under [key] in [o], when it is a finite one; null when there is none, it is null
     * or a string, or it is not finite. JSONObject.put refuses a NaN or an infinity (it throws),
     * and optDouble gives NaN for anything missing: every number of a decoder's line is read
     * through this, so that a field it left out (or printed as null: cJSON's non-finite number)
     * makes that field absent, or the record refused, and never an exception on the decoder's
     * reading thread.
     */
    fun real(o: JSONObject?, key: String): Double? = (o?.opt(key) as? Number)?.toDouble()?.takeIf { it.isFinite() }

    /** Why [o] is not a record of [specs]; null when it is one. */
    fun problem(o: JSONObject, specs: Map<String, Spec>, required: Set<String>): String? {
        required.firstOrNull { !o.has(it) }?.let { return "it lacks $it" }
        for (k in o.keys()) {
            val spec = specs[k] ?: return "a field outside the contract: $k"
            val v = o.get(k)
            if (spec is Obj) {
                if (v !is JSONObject) return "$k is not an object"
                problem(v, spec.specs, spec.required)?.let { return "$k: $it" }
                continue
            }
            val ok = when (spec) {
                // a whole number as the JSON parser gives one (Android's: Integer or Long), not a decimal
                is Whole -> (v is Int || v is Long) && (v as Number).toLong() in spec.min..spec.max
                is Real -> v is Number && v.toDouble().isFinite() && v.toDouble() in spec.min..spec.max
                is OneOf -> v is String && v in spec.values
                is Text -> v is String && spec.pattern.matches(v)
                Flag -> v is Boolean
                is Obj -> true
            }
            if (!ok) return "$k is $v, which the contract does not allow"
        }
        return null
    }

    fun parse(line: String): JSONObject? = try {
        if (line.trimStart().startsWith("{")) JSONObject(line) else null
    } catch (_: JSONException) {
        null
    }

    /**
     * A registration from an ACARS address field (".N123AB", "F-GSPN", " TEST01"): without its
     * leading dots and spaces, upper case; null when nothing of the contract's charset is left.
     */
    fun registration(raw: String?): String? {
        val r = raw?.trim()?.trimStart('.', ' ')?.uppercase(Locale.US) ?: return null
        return r.takeIf { REGISTRATION.matches(it) }
    }

    /** A flight id, trimmed; null when empty or outside the contract's charset */
    fun flight(raw: String?): String? = raw?.trim()?.uppercase(Locale.US)?.takeIf { FLIGHT.matches(it) }

    /**
     * The first ADS-C basic report (or emergency basic report) in [o], a decoder's libacars tree,
     * as a datalink position; only from an ARINC 622 message whose CRC was good. Null when there
     * is none, or its values are outside the contract's.
     */
    fun adscPosition(o: JSONObject?): JSONObject? {
        val arinc = o?.let { find(it, "arinc622") } ?: return null
        if (arinc.optBoolean("crc_ok", false) != true) return null
        val r = find(arinc, "basic_report") ?: find(arinc, "emerg_basic_report") ?: return null
        val lat = real(r, "lat") ?: return null
        val lon = real(r, "lon") ?: return null
        val alt = real(r, "alt") ?: return null
        val p = JSONObject().put("source", "adsc").put("lat", round6(lat)).put("lon", round6(lon)).put("alt_ft", Math.round(alt))
        real(r, "ts_sec")?.let { p.put("report_ts_s", it) }
        // libacars gives -1 for "navigation capability lost": no accuracy then
        real(r, "pos_accuracy_nm")?.takeIf { it >= 0 }?.let { p.put("accuracy_nm", it) }
        return p.takeIf { problem(it, POSITION.specs, POSITION.required) == null }
    }

    /** The first object under [key] anywhere in [o] (objects and arrays, depth first) */
    fun find(o: Any?, key: String, depth: Int = 0): JSONObject? {
        if (depth > 32) return null
        when (o) {
            is JSONObject -> {
                (o.opt(key) as? JSONObject)?.let { return it }
                for (k in o.keys()) find(o.opt(k), key, depth + 1)?.let { return it }
            }
            is JSONArray -> for (i in 0 until o.length()) find(o.opt(i), key, depth + 1)?.let { return it }
        }
        return null
    }

    /** Degrees to 6 decimals (about 0.1 m), as the uat978 contract writes them */
    fun round6(v: Double): Double = if (v.isFinite()) Math.round(v * 1e6) / 1e6 else v

    /** A level in dB to 1 decimal */
    fun round1(v: Double): Double = if (v.isFinite()) Math.round(v * 10) / 10.0 else v
}
