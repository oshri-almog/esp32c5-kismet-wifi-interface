package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.source.Datalink.Flag
import io.github.oshrialmog.kismetremote.source.Datalink.OneOf
import io.github.oshrialmog.kismetremote.source.Datalink.Real
import io.github.oshrialmog.kismetremote.source.Datalink.Text
import io.github.oshrialmog.kismetremote.source.Datalink.Whole
import org.json.JSONObject
import java.util.Locale

/**
 * dumpvdl2's frames (its JSON output, one AVLC frame a line) as Kismet gets them: JSON records of
 * type "vdl2" on the dongle's rtladsb source, which this project's ADS-B extension (kismet/phy_adsb_ext.cc)
 * puts on the aircraft: the same device as its 1090 MHz ADS-B, for a VDL2 aircraft address
 * is its ICAO 24-bit address. The app's docs have the contract (the vdl2 JSON contract).
 *
 * One record a frame that has an aircraft at one end; frames between ground stations, and those
 * a ground station sends to all stations (GSIF), are skipped. A record holds the aircraft's
 * address, the ground station's, which way the frame went, the channel, levels and frequency
 * skew, the frame's kind, and, from an ACARS message inside it, the registration, flight id,
 * label, block id, mode and acknowledgement: never its text. A position the aircraft gave (an XID
 * location, 0.1 degrees and 1000 ft; an ADS-C basic report from an ARINC 622 message with a good
 * CRC) goes in "datalink_position", with its time: never the device's position.
 */
object Vdl2Adapter {
    const val JSON_TYPE = "vdl2"

    private val SPECS: Map<String, Datalink.Spec> = linkedMapOf(
        "address" to Text(Datalink.ADDRESS),
        "icao" to Flag,
        "direction" to OneOf(setOf("air_to_ground", "ground_to_air", "air_to_air", "air_to_all")),
        "airborne" to Flag,
        "gs_address" to Text(Regex("^[0-9a-f]{6}$")),
        "freq_khz" to Whole(118_000, 137_000),
        "rx_time_ms" to Whole(0, 9_999_999_999_999),
        "sig_level_db" to Real(-150.0, 30.0),
        "noise_level_db" to Real(-150.0, 30.0),
        "freq_skew_ppm" to Real(-1000.0, 1000.0),
        "fec_octets" to Whole(0, 255),
        "frame_type" to OneOf(setOf("I", "S", "U")),
        "command" to Text(Regex("^[A-Za-z0-9 ()_x]{1,32}$")),
        "xid_type" to Text(Regex("^[A-Z0-9_]{1,32}$")),
        "registration" to Text(Datalink.REGISTRATION),
        "flight" to Text(Datalink.FLIGHT),
        "label" to Text(Datalink.LABEL),
        "block_id" to Text(Datalink.CHAR),
        "mode" to Text(Datalink.CHAR),
        "ack" to Text(Regex("^([\\x21-\\x7e]|NAK)$")),
        "datalink_position" to Datalink.POSITION,
    )

    /** Every field the contract has */
    val FIELDS: Set<String> = SPECS.keys

    /** Those every record has */
    val REQUIRED: Set<String> = setOf("address", "icao", "direction", "freq_khz", "rx_time_ms", "sig_level_db", "noise_level_db", "freq_skew_ppm", "frame_type")

    /** Why a record is not one the contract allows; null for one it allows */
    fun problem(json: String): String? {
        val o = Datalink.parse(json) ?: return "not a JSON object"
        Datalink.problem(o, SPECS, REQUIRED)?.let { return it }
        // every aircraft address VDL2 has is an ICAO one: the field is there for a later kind
        if (o.get("icao") != true) return "icao is false, which the contract does not allow"
        val fromAircraft = o.getString("direction").startsWith("air_")
        if (fromAircraft != o.has("airborne")) return "airborne goes with a frame from the aircraft, and only with one"
        if (!fromAircraft && o.has("flight")) return "a flight id in a frame to the aircraft"
        if (!fromAircraft && o.has("datalink_position")) return "a position in a frame to the aircraft"
        return null
    }

    /** What dumpvdl2's [line] gives Kismet: a record, or why there is none */
    fun adapt(line: String): Datalink.Out {
        val top = Datalink.parse(line) ?: return Datalink.Refused("not dumpvdl2's JSON (the line is not shown: it may hold message text)")
        val v = top.optJSONObject("vdl2") ?: return Datalink.Refused("no vdl2 object in dumpvdl2's line")
        val avlc = v.optJSONObject("avlc") ?: return Datalink.Skipped("a frame without AVLC")
        val src = avlc.optJSONObject("src")
        val dst = avlc.optJSONObject("dst")
        val srcAir = src?.optString("type") == "Aircraft"
        val dstAir = dst?.optString("type") == "Aircraft"
        val srcGs = src?.optString("type") == "Ground station"
        val dstGs = dst?.optString("type") == "Ground station"
        val aircraft = when {
            srcAir -> src!!
            dstAir -> dst!!
            else -> return Datalink.Skipped("no aircraft in the frame")
        }
        val address = aircraft.optString("addr").lowercase(Locale.US)
        if (!Datalink.ADDRESS.matches(address)) return Datalink.Refused("an aircraft address that is not 24 bits of hex: ${aircraft.optString("addr").take(12)}")
        val r = JSONObject()
        r.put("address", address)
        r.put("icao", true)  // an AVLC aircraft address (type 1) is the ICAO 24-bit address
        r.put(
            "direction",
            when {
                srcAir && dstGs -> "air_to_ground"
                srcAir && dstAir -> "air_to_air"
                srcAir -> "air_to_all"
                else -> "ground_to_air"
            },
        )
        // dumpvdl2 prints the source's air/ground state (it travels in the destination field)
        if (srcAir) r.put("airborne", src!!.optString("status") != "On ground")
        val gs = if (srcGs) src else if (dstGs) dst else null
        gs?.optString("addr")?.lowercase(Locale.US)?.takeIf { Regex("^[0-9a-f]{6}$").matches(it) }?.let { r.put("gs_address", it) }
        val freq = v.optLong("freq", 0L)
        r.put("freq_khz", (freq + 500) / 1000)
        val t = v.optJSONObject("t")
        val ms = if (t != null) t.optLong("sec") * 1000 + t.optLong("usec") / 1000 else System.currentTimeMillis()
        r.put("rx_time_ms", ms)
        // the three the contract has always: a line without one of them (or with null) is refused
        for ((key, field) in listOf("sig_level" to "sig_level_db", "noise_level" to "noise_level_db", "freq_skew" to "freq_skew_ppm")) {
            val x = Datalink.real(v, key) ?: return Datalink.Refused("a dumpvdl2 frame without its $key")
            r.put(field, Datalink.round1(x))
        }
        if (v.has("octets_corrected_by_fec")) r.put("fec_octets", v.optLong("octets_corrected_by_fec"))
        r.put("frame_type", avlc.optString("frame_type"))
        avlc.optString("cmd").takeIf { it.isNotEmpty() }?.let { r.put("command", it) }
        val xid = avlc.optJSONObject("xid")
        if (xid != null && !xid.optBoolean("err", true)) {
            xid.optString("type").takeIf { it.isNotEmpty() }?.let { r.put("xid_type", it) }
            // a position only from what the aircraft sent
            if (srcAir) xidPosition(xid)?.let { r.put("datalink_position", it) }
        }
        val acars = avlc.optJSONObject("acars")
        if (acars != null && !acars.optBoolean("err", true)) {
            Datalink.registration(acars.optString("reg"))?.let { r.put("registration", it) }
            // a flight id only in what the aircraft sent (the contract: downlinks)
            if (srcAir) Datalink.flight(acars.optString("flight"))?.let { r.put("flight", it) }
            acars.optString("label").takeIf { Datalink.LABEL.matches(it) }?.let { r.put("label", it) }
            acars.optString("blk_id").takeIf { Datalink.CHAR.matches(it) }?.let { r.put("block_id", it) }
            acars.optString("mode").takeIf { Datalink.CHAR.matches(it) }?.let { r.put("mode", it) }
            acars.optString("ack").let { a -> if (a == "!") "NAK" else a }.takeIf { it == "NAK" || Datalink.CHAR.matches(it) }?.let { r.put("ack", it) }
            // a position only from what the aircraft sent
            if (srcAir && !r.has("datalink_position")) Datalink.adscPosition(acars)?.let { r.put("datalink_position", it) }
        }
        val json = r.toString()
        problem(json)?.let { return Datalink.Refused("a vdl2 record outside the contract ($it)") }
        return Datalink.Record(JSON_TYPE, json, summary(r))
    }

    /**
     * The aircraft location parameter of an XID: 0.1 degrees, 1000 ft. dumpvdl2 lists an XID's
     * parameters as {"name": ..., "value": ...} in "vdl_params" (and "pub_params"); this one is
     * {"name": "ac_location", "value": {"loc": {"lat": ..., "lon": ...}, "alt": ...}}.
     */
    private fun xidPosition(xid: JSONObject): JSONObject? {
        val loc = listOf("vdl_params", "pub_params").firstNotNullOfOrNull { key ->
            val list = xid.optJSONArray(key) ?: return@firstNotNullOfOrNull null
            (0 until list.length()).mapNotNull { list.optJSONObject(it) }
                .firstOrNull { it.optString("name") == "ac_location" }?.optJSONObject("value")
        } ?: return null
        val ll = loc.optJSONObject("loc") ?: return null
        val lat = Datalink.real(ll, "lat") ?: return null
        val lon = Datalink.real(ll, "lon") ?: return null
        val alt = Datalink.real(loc, "alt") ?: return null
        val p = JSONObject().put("source", "xid").put("lat", Datalink.round6(lat)).put("lon", Datalink.round6(lon)).put("alt_ft", Math.round(alt))
        return p.takeIf { Datalink.problem(it, Datalink.POSITION.specs, Datalink.POSITION.required) == null }
    }

    /** "last: VDL2 f00001 TEST01 TST001", for the card */
    fun summary(r: JSONObject): String =
        "last: VDL2 ${r.optString("address")}" + listOf("registration", "flight").mapNotNull { r.optString(it).ifEmpty { null } }.joinToString("") { " $it" }
}
