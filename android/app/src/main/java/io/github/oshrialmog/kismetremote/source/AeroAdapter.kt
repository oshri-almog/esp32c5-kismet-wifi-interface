package io.github.oshrialmog.kismetremote.source

import org.json.JSONException
import org.json.JSONObject
import java.util.Locale

/**
 * kr-aero's lines (native/kraero.cpp) as Kismet's records and as the card's status:
 *
 * - a message kr-aero heard ({"kr":"msg"}) becomes a JSON record of type "satcom" on the
 *   dongle's rtladsb source, in the contract's form (the app's docs: the satcom JSON contract),
 *   for Kismet's ADS-B phy with this project's extension: the aircraft's AES ID, which is its
 *   ICAO 24-bit address (the same device as its 1090 MHz ADS-B), the ground earth station, the
 *   ACARS registration, label, block ID and mode, whether the message has text, the channel and
 *   its level. Only those: the record is built field by field from kr-aero's, each checked for
 *   its JSON type and its values, so nothing else kr-aero might print, the message text above
 *   all, can reach Kismet. kr-aero never prints the text either. A line that does not hold to
 *   that is not sent, and [Problem] says why;
 * - kr-aero's start, the dongle's frequency error it found ({"kr":"offset"}) and its counts
 *   ({"kr":"stats"}) for the card and the log;
 * - kr-aero's configuration error ({"kr":"error"}) for Kismet's messages, the card and the log.
 *
 * Nothing leaves the phone but to the user's own Kismet: no aggregator, no other upload.
 */
class AeroAdapter {
    sealed interface Out
    /** A record for Kismet, of type [JSON_TYPE]: the JSON */
    data class Record(val json: String) : Out
    /** For the card */
    data class Status(val text: String) : Out
    /** For the debug log */
    data class Log(val text: String) : Out
    /** kr-aero's error, or a line the contract does not allow (not sent): for the card's warning line, Kismet's messages and the log */
    data class Problem(val text: String) : Out

    /** "last: Aero f00001 TEST01 H1 on 1545.114 MHz", for the card */
    @Volatile var last: String? = null; private set

    /** The dongle's frequency error kr-aero found, Hz; null until it found one */
    @Volatile var offsetHz: Long? = null; private set

    fun adapt(line: String): List<Out> {
        // a line's content is never logged as it came (as for the other datalinks): its length only
        val o = parse(line) ?: return if (line.isBlank()) emptyList() else listOf(Log("kr-aero: a line that is not JSON (${line.trim().length} characters), not sent"))
        return when (o.optString("kr")) {
            "msg" -> {
                val r = record(o)
                if (r is String) {
                    listOf(Problem("kr-aero: a message not sent to Kismet (outside the satcom contract): $r"))
                } else {
                    val rec = r as JSONObject
                    last = summary(rec)
                    listOf(Record(rec.toString()))
                }
            }
            "start" -> {
                val n = o.optInt("channels")
                val text = "listening on $n channel${if (n == 1) "" else "s"}, looking for the dongle's frequency error"
                listOf(Log(String.format(Locale.US, "kr-aero: started at %.3f MHz, %d samples/s; %s", o.optLong("center_hz") / 1e6, o.optLong("rate"), text)), Status(text))
            }
            "offset" -> {
                val off = o.optLong("offset_hz")
                offsetHz = off
                val text = String.format(Locale.US, "the dongle is %+d Hz off (%d channels heard)", off, o.optInt("lit"))
                listOf(Log("kr-aero: $text"), Status(text))
            }
            "stats" -> {
                val text = String.format(
                    Locale.US, "%d of %d channels heard, %d locked, %d messages",
                    o.optInt("lit"), o.optInt("channels"), o.optInt("locked"), o.optLong("messages"),
                )
                val restarts = o.optInt("restarts")
                val more = if (restarts > 0) ", its decoder started again $restarts time${if (restarts == 1) "" else "s"} on a channel it had lost" else ""
                listOf(Log("kr-aero: $text, ${o.optLong("calls")} C-channel assignments (not sent)$more"), Status(text))
            }
            "error" -> listOf(Problem("kr-aero: ${o.optString("message")}"), Status("error: ${o.optString("message")}"))
            else -> listOf(Log("kr-aero: a line of a kind the app does not know (${line.trim().length} characters), not sent"))
        }
    }

    companion object {
        const val JSON_TYPE = "satcom"
        const val LINK = "aero"

        /** Every field an aero record of the satcom contract has (contract: "Fields") */
        val FIELDS: Set<String> = setOf(
            "link", "kind", "direction", "address", "icao", "ges", "registration", "label", "block_id", "mode", "has_text",
            "freq_khz", "bps", "snr_db", "ebno_db",
        )

        /** Those every record has */
        val REQUIRED: Set<String> = setOf("link", "kind", "direction", "address", "icao", "ges", "freq_khz", "bps")

        /** Those only an ACARS message has */
        val ACARS_ONLY: Set<String> = setOf("registration", "label", "block_id", "mode", "has_text")

        /** The channels' frequencies the contract allows: the Inmarsat L-band forward links, 1525-1559 MHz */
        val FREQ_HZ: LongRange = 1_525_000_000L..1_559_000_000L

        val RATES = setOf(600, 1200, 10500)

        private val HEX6 = Regex("^[0-9a-f]{6}$")
        private val REGISTRATION = Regex("^[A-Z0-9-]{1,7}$")
        /** A label, block ID or mode character: printable ASCII but space, '"' and '\' */
        private val PLAIN = Regex("^[!#-\\[\\]-~]+$")

        /**
         * The contract's record of kr-aero's message [o], built field by field; or, as a String,
         * why there is none. Its own fields only, of their JSON types and values: kr-aero's other
         * keys (none are expected) never reach Kismet.
         */
        fun record(o: JSONObject): Any {
            val kind = o.opt("kind")
            if (kind != "acars" && kind != "data") return "kind is ${o.opt("kind")}"
            val aes = o.opt("aes") as? String ?: return "it has no AES ID"
            if (!HEX6.matches(aes) || aes == "000000") return "the AES ID $aes is not 6 lowercase hex digits (and not 0)"
            val ges = whole(o.opt("ges")) ?: return "it has no ground earth station"
            if (ges !in 0..255) return "the ground earth station is $ges"
            val freq = whole(o.opt("freq_hz")) ?: return "it has no frequency"
            if (freq !in FREQ_HZ) return "the frequency $freq Hz is outside 1525-1559 MHz"
            val bps = whole(o.opt("bps"))?.toInt() ?: return "it has no bit rate"
            if (bps !in RATES) return "the bit rate is $bps"
            val r = JSONObject()
            r.put("link", LINK)
            r.put("kind", kind)
            // the L-band channels carry the ground-to-air direction only (the Iridium link's name for it)
            r.put("direction", "ground_to_air")
            r.put("address", aes)
            // the AES ID is the aircraft's ICAO 24-bit address
            r.put("icao", true)
            r.put("ges", ges)
            if (kind == "acars") {
                (o.opt("reg") as? String)?.takeIf { REGISTRATION.matches(it) }?.let { r.put("registration", it) }
                (o.opt("label") as? String)?.takeIf { it.length == 2 && PLAIN.matches(it) }?.let { r.put("label", it) }
                (o.opt("bi") as? String)?.takeIf { it.length == 1 && PLAIN.matches(it) }?.let { r.put("block_id", it) }
                (o.opt("mode") as? String)?.takeIf { it.length == 1 && PLAIN.matches(it) }?.let { r.put("mode", it) }
                val text = o.opt("text") as? Boolean ?: return "an ACARS message without its text flag"
                r.put("has_text", text)
            }
            // in kHz, as the Iridium link gives it: the channels are 2.5 kHz or more apart
            r.put("freq_khz", Math.round(freq / 1000.0))
            r.put("bps", bps)
            level(o.opt("snr_db"))?.let { r.put("snr_db", it) }
            level(o.opt("ebno_db"))?.let { r.put("ebno_db", it) }
            return r
        }

        /**
         * Why a satcom record of the aero link does not hold to the contract, for the tests and
         * the check of fixtures; null for one that does.
         */
        fun problem(line: String): String? {
            val o = try {
                JSONObject(line)
            } catch (_: JSONException) {
                return "not a JSON object"
            }
            REQUIRED.firstOrNull { !o.has(it) }?.let { return "it lacks $it" }
            o.keys().asSequence().firstOrNull { it !in FIELDS }?.let { return "a field outside the contract: $it" }
            if (o.opt("link") != LINK) return "link is ${o.opt("link")}"
            if (o.opt("direction") != "ground_to_air") return "direction is ${o.opt("direction")}"
            if (o.opt("icao") != true) return "icao is ${o.opt("icao")}"
            val kind = o.opt("kind")
            if (kind == "data") ACARS_ONLY.firstOrNull { o.has(it) }?.let { return "$it in a data record" }
            if (kind == "acars" && !o.has("has_text")) return "an acars record without has_text"
            // the rest as kr-aero's message would give it
            val back = JSONObject().put("kind", kind).put("aes", o.opt("address")).put("ges", o.opt("ges"))
                .put("freq_hz", whole(o.opt("freq_khz"))?.let { it * 1000 }).put("bps", o.opt("bps"))
            mapOf("registration" to "reg", "label" to "label", "block_id" to "bi", "mode" to "mode", "has_text" to "text", "snr_db" to "snr_db", "ebno_db" to "ebno_db")
                .forEach { (k, v) -> if (o.has(k)) back.put(v, o.get(k)) }
            val r = record(back)
            if (r is String) return r
            val again = r as JSONObject
            // a field the record would leave out (a value outside its range) is a field the contract does not allow
            o.keys().asSequence().firstOrNull { !again.has(it) || !same(again.get(it), o.get(it)) }?.let {
                return "$it is ${o.get(it)}, which the contract does not allow"
            }
            return null
        }

        /** "last: Aero f00001 TEST01 H1 on 1545.114 MHz" */
        fun summary(r: JSONObject): String {
            val reg = r.optString("registration").let { if (it.isEmpty()) "" else " $it" }
            val label = r.optString("label").let { if (it.isEmpty()) "" else " $it" }
            return "last: Aero ${r.optString("address")}$reg$label on ${mhz(r.optLong("freq_khz") * 1000)} MHz"
        }

        /** The same value: numbers by their value (12 and 12.0 alike), the rest as they are */
        private fun same(a: Any?, b: Any?): Boolean =
            if (a is Number && b is Number) a.toDouble() == b.toDouble() else a == b

        /** A whole number as the JSON parser gives one, not a decimal or a string */
        private fun whole(v: Any?): Long? = when (v) {
            is Int -> v.toLong()
            is Long -> v
            else -> null
        }

        /** A level in dB, -50 to 100, to a tenth; null for anything else */
        private fun level(v: Any?): Double? {
            val d = (v as? Number)?.toDouble() ?: return null
            if (d.isNaN() || d < -50.0 || d > 100.0) return null
            return Math.round(d * 10.0) / 10.0
        }

        private fun parse(line: String): JSONObject? {
            if (!line.trimStart().startsWith("{")) return null
            return try {
                JSONObject(line)
            } catch (_: JSONException) {
                null
            }
        }

        fun mhz(hz: Long): String = String.format(Locale.US, "%.3f", hz / 1e6)
    }
}
