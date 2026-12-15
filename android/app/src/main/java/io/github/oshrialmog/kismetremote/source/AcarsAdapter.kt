package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.source.Datalink.OneOf
import io.github.oshrialmog.kismetremote.source.Datalink.Real
import io.github.oshrialmog.kismetremote.source.Datalink.Text
import io.github.oshrialmog.kismetremote.source.Datalink.Whole
import org.json.JSONObject

/**
 * acarsdec's messages (its JSON output, one ACARS block a line) as Kismet gets them: JSON records
 * of type "acars" on the dongle's rtladsb source, which this project's ADS-B extension (kismet/phy_adsb_ext.cc)
 * keys by the registration: VHF ACARS carries no ICAO address, so a record joins the
 * aircraft's 1090 MHz device only once a VDL2 frame has paired that registration with its
 * address. The app's docs have the contract (the acars JSON contract).
 *
 * One record a block that names an aircraft (its address field, the registration); others (a
 * ground station's squitter, an all-dots address) are skipped. A record holds the registration,
 * the flight id (downlinks), label, block id, mode, acknowledgement, the channel, level and
 * corrected errors: never the message text, its message number, the departure or destination
 * acarsdec reads out of the text, or anything else libacars decoded of it. An ADS-C basic report
 * the aircraft sent (an ARINC 622 message with a good CRC) goes in "datalink_position", with its
 * time: never the device's position.
 */
object AcarsAdapter {
    const val JSON_TYPE = "acars"

    private val SPECS: Map<String, Datalink.Spec> = linkedMapOf(
        "registration" to Text(Datalink.REGISTRATION),
        "direction" to OneOf(setOf("downlink", "uplink")),
        "flight" to Text(Datalink.FLIGHT),
        "label" to Text(Datalink.LABEL),
        "block_id" to Text(Datalink.CHAR),
        "mode" to Text(Datalink.CHAR),
        "ack" to Text(Regex("^([\\x21-\\x7e]|NAK)$")),
        "freq_khz" to Whole(118_000, 137_000),
        "rx_time_ms" to Whole(0, 9_999_999_999_999),
        "level_db" to Real(-150.0, 30.0),
        "noise_db" to Real(-150.0, 30.0),
        "errors" to Whole(0, 255),
        // an ADS-C report alone: VHF ACARS has no XID
        "datalink_position" to Datalink.position(setOf("adsc")),
    )

    val FIELDS: Set<String> = SPECS.keys

    val REQUIRED: Set<String> = setOf("registration", "direction", "label", "block_id", "mode", "freq_khz", "rx_time_ms", "level_db")

    /** Why a record is not one the contract allows; null for one it allows */
    fun problem(json: String): String? {
        val o = Datalink.parse(json) ?: return "not a JSON object"
        Datalink.problem(o, SPECS, REQUIRED)?.let { return it }
        if (o.has("flight") && o.getString("direction") != "downlink") return "a flight id in an uplink"
        if (o.has("datalink_position") && o.getString("direction") != "downlink") return "a position in an uplink"
        return null
    }

    /** What acarsdec's [line] gives Kismet: a record, or why there is none */
    fun adapt(line: String, now: Long = System.currentTimeMillis()): Datalink.Out {
        val m = Datalink.parse(line) ?: return Datalink.Refused("not acarsdec's JSON (the line is not shown: it may hold message text)")
        if (!m.has("label") || !m.has("freq")) return Datalink.Refused("not an acarsdec message")
        val blk = m.optString("block_id")
        if (blk.isEmpty()) return Datalink.Skipped("a block without a block id (no address)")
        val reg = Datalink.registration(m.optString("tail")) ?: return Datalink.Skipped("no registration in the address field")
        val r = JSONObject()
        r.put("registration", reg)
        // ACARS: a block id 0-9 is the aircraft's (a downlink), A-Z and others the ground's
        val down = blk[0] in '0'..'9'
        r.put("direction", if (down) "downlink" else "uplink")
        if (down) Datalink.flight(m.optString("flight"))?.let { r.put("flight", it) }
        m.optString("label").let { if (it.length == 2 && it[1] == '\u007f') it[0] + "d" else it }
            .takeIf { Datalink.LABEL.matches(it) }?.let { r.put("label", it) }
        blk.takeIf { Datalink.CHAR.matches(it) }?.let { r.put("block_id", it) }
        m.optString("mode").takeIf { Datalink.CHAR.matches(it) }?.let { r.put("mode", it) }
        // acarsdec: false for a NAK, else the acknowledgement character
        val ack = m.opt("ack")
        (if (ack == false) "NAK" else ack as? String)?.takeIf { it == "NAK" || Datalink.CHAR.matches(it) }?.let { r.put("ack", it) }
        r.put("freq_khz", Math.round((Datalink.real(m, "freq") ?: 0.0) * 1000))
        val ts = Datalink.real(m, "timestamp")
        r.put("rx_time_ms", if (ts != null && ts > 0) Math.round(ts * 1000) else now)
        // the contract has the level always: a line without one (cJSON prints a non-finite number as null) is refused
        val level = Datalink.real(m, "level") ?: return Datalink.Refused("an acarsdec message without its level")
        r.put("level_db", Datalink.round1(level))
        // acarsdec's noise floor is a long average: with no noise at all (a generated file) it
        // goes below the contract's range, and is then left out, not the record
        Datalink.real(m, "noise")?.takeIf { it in -150.0..30.0 }?.let { r.put("noise_db", Datalink.round1(it)) }
        (m.opt("error") as? Number)?.let { r.put("errors", it.toLong()) }
        if (down) Datalink.adscPosition(m.optJSONObject("libacars"))?.let { r.put("datalink_position", it) }
        val json = r.toString()
        problem(json)?.let { return Datalink.Refused("an acars record outside the contract ($it)") }
        return Datalink.Record(JSON_TYPE, json, summary(r))
    }

    /** "last: ACARS TEST05 TST005 H1", for the card */
    fun summary(r: JSONObject): String =
        "last: ACARS ${r.optString("registration")}" + (r.optString("flight").ifEmpty { null }?.let { " $it" } ?: "") + " ${r.optString("label")}"
}
