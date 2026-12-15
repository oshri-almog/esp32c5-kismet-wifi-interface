package io.github.oshrialmog.kismetremote.source

import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.time.Instant
import java.time.LocalTime
import java.time.ZoneOffset
import java.time.ZonedDateTime
import java.time.format.DateTimeFormatter
import java.util.Locale

/**
 * dumphfdl's JSON lines (one a decoded PDU: --output decoded:json) as Kismet's records, in the
 * forms of the hfdl JSON contract (the app's docs: Aircraft and radiosondes):
 *
 * - **"hfdl"**, an aircraft: one record a PDU an aircraft sent (downlink) or was sent (uplink),
 *   with its HFDL aircraft id, the ground station and frequency, its ICAO address when the PDU
 *   carries it or dumphfdl learnt it from the logon, its flight and registration, and a position
 *   it reported (performance and frequency data), with that position's own time;
 * - **"hfdl_gs"**, a ground station heard: its squitters (SPDUs) and its uplinks, with the
 *   frequency, the levels, and its published location from the system table.
 *
 * Only identifiers, positions and link, channel and level metadata. Each record is built here
 * from a whitelist of fields, never by passing dumphfdl's on: no ACARS message text, no sublabel
 * or MFI, nothing of the ACARS applications (CPDLC, ADS-C, and the rest libacars decodes), none
 * of the system table's or the PDU statistics' detail. A PDU that failed its CRC (err) is not
 * sent. Nothing leaves the phone but to the user's own Kismet: no aggregator, no other upload.
 *
 * The log and the card never get a decoder line itself, only what the app made of it: a line
 * that is not a PDU's is counted, not shown.
 */
class HfdlAdapter(private val table: HfdlSystemTable? = null) {
    /** The contract's JSON types of the fields */
    enum class Kind { TEXT, INT, NUMBER, BOOL, INT_ARRAY }

    /** "last: F0F0F1 TST001 via <station> on 8885 kHz", for the card */
    @Volatile var lastAircraft: String? = null; private set

    /** PDUs decoded (lines that were a PDU's), and those dropped: CRC errors, outside the contract */
    @Volatile var pdus = 0L; private set
    @Volatile var dropped = 0L; private set

    /** The last ground-station record's frame: an uplink to several aircraft is one frame, and one record */
    private var lastGsFrame: String? = null

    fun adapt(line: String): List<SondeAdapter.Out> {
        if (line.isBlank()) return emptyList()
        val root = try {
            JSONObject(line)
        } catch (_: JSONException) {
            dropped++
            return listOf(SondeAdapter.Log("dumphfdl: a line that is not JSON (${line.length} characters), not sent"))
        }
        val h = root.optJSONObject("hfdl") ?: run {
            dropped++
            return listOf(SondeAdapter.Log("dumphfdl: a line without an hfdl PDU, not sent"))
        }
        pdus++
        val out = mutableListOf<SondeAdapter.Out>()
        val meta = Meta.of(h) ?: run {
            dropped++
            return listOf(SondeAdapter.Problem("an HFDL PDU without its frequency or time: not sent"))
        }
        val spdu = h.optJSONObject("spdu")
        val lpdu = h.optJSONObject("lpdu")
        when {
            spdu != null -> {
                if (spdu.optBoolean("err", true)) return dropErr()
                squitter(spdu, meta)?.let { out += it }
            }
            lpdu != null -> {
                if (lpdu.optBoolean("err", true)) return dropErr()
                out += lpdu(lpdu, meta)
            }
            else -> {
                dropped++
                return listOf(SondeAdapter.Log("dumphfdl: a PDU that is neither an SPDU nor an LPDU, not sent"))
            }
        }
        // each record held to the contract once more, as built: one outside it is not sent
        return out.map { o ->
            if (o is SondeAdapter.Record) {
                problem(o.jsonType, JSONObject(o.json))?.let {
                    dropped++
                    return@map SondeAdapter.Problem("an HFDL record outside the ${o.jsonType} contract, not sent: $it")
                }
            }
            o
        }
    }

    private fun dropErr(): List<SondeAdapter.Out> {
        dropped++
        return emptyList()  // a CRC error: dumphfdl prints none unless asked (--output-corrupted-pdus)
    }

    /** What every PDU's line has: its frequency, time, rate, slot and levels */
    private class Meta(val freqKhz: Int, val rxMs: Long, val bitRate: Int?, val slot: String?, val sig: Double?, val noise: Double?, val skew: Double?) {
        val frame: String get() = "$freqKhz/$rxMs"
        companion object {
            fun of(h: JSONObject): Meta? {
                val freq = number(h, "freq") ?: return null
                val t = h.optJSONObject("t") ?: return null
                val sec = number(t, "sec") ?: return null
                val usec = number(t, "usec") ?: 0.0
                if (freq < 1e6 || freq > 30e6 || sec < 0) return null
                val bitRate = number(h, "bit_rate")?.toInt()?.takeIf { it in BIT_RATES }
                val slot = when (h.opt("slot")) {
                    "S" -> "single"
                    "D" -> "double"
                    else -> null
                }
                return Meta(
                    Math.round(freq / 1000.0).toInt(), sec.toLong() * 1000 + (usec.toLong() / 1000), bitRate, slot,
                    number(h, "sig_level"), number(h, "noise_level"), number(h, "freq_skew"),
                )
            }
        }
    }

    /** A squitter: the ground station that sent it, as heard */
    private fun squitter(spdu: JSONObject, m: Meta): SondeAdapter.Out? {
        val src = spdu.optJSONObject("src") ?: return null
        val gs = gsId(src) ?: return null
        val r = gsRecord(gs, m, "squitter")
        spdu.optIntOrNull("systable_version")?.takeIf { it in 0..4095 }?.let { r.put("systable_version", it) }
        // its own entry of the status it sends: whether it is synchronised to UTC, and its frequencies in use
        val list = spdu.optJSONArray("gs_status")
        if (list != null) {
            for (i in 0 until list.length()) {
                val e = list.optJSONObject(i) ?: continue
                if (gsId(e.optJSONObject("gs")) != gs) continue
                (e.opt("utc_sync") as? Boolean)?.let { r.put("utc_sync", it) }
                val freqs = e.optJSONArray("freqs")
                val khz = (0 until (freqs?.length() ?: 0)).mapNotNull { freqs?.optJSONObject(it)?.let { f -> number(f, "freq") } }
                    .map { Math.round(it).toInt() }.filter { it in FREQ_KHZ }.distinct()
                if (khz.isNotEmpty()) r.put("active_freqs_khz", JSONArray(khz))
                break
            }
        }
        lastGsFrame = m.frame
        return SondeAdapter.Record(GS_JSON_TYPE, r.toString())
    }

    private fun gsRecord(gs: Int, m: Meta, via: String): JSONObject {
        val r = JSONObject()
        r.put("gs_id", gs)
        val st = table?.station(gs)
        st?.name?.takeIf { validName(it) }?.let { r.put("gs_name", it) }
        r.put("freq_khz", m.freqKhz)
        r.put("heard_via", via)
        m.bitRate?.let { r.put("bit_rate", it) }
        m.slot?.let { r.put("slot", it) }
        levels(r, m)
        if (st != null && st.lat in -90.0..90.0 && st.lon in -180.0..180.0) {
            r.put("gs_lat", round6(st.lat))
            r.put("gs_lon", round6(st.lon))
        }
        r.put("rx_time_ms", m.rxMs)
        return r
    }

    private fun levels(r: JSONObject, m: Meta) {
        val sig = m.sig?.takeIf { it in LEVEL_DB }
        val noise = m.noise?.takeIf { it in LEVEL_DB }
        if (sig != null && noise != null) {
            r.put("sig_level_db", round1(sig))
            r.put("noise_level_db", round1(noise))
            r.put("snr_db", round1(sig - noise))
        }
        m.skew?.takeIf { it in -100.0..100.0 }?.let { r.put("freq_skew_hz", round1(it)) }
    }

    /** An LPDU: the aircraft's record, and for an uplink the ground station's, once a frame */
    private fun lpdu(l: JSONObject, m: Meta): List<SondeAdapter.Out> {
        val src = l.optJSONObject("src") ?: return emptyList()
        val dst = l.optJSONObject("dst") ?: return emptyList()
        val down = src.optString("type") == AIRCRAFT
        val up = dst.optString("type") == AIRCRAFT
        if (down == up) {
            dropped++
            return listOf(SondeAdapter.Log("dumphfdl: an LPDU neither from nor to an aircraft, not sent"))
        }
        val ac = if (down) src else dst
        val gsEntity = if (down) dst else src
        val gs = gsId(gsEntity) ?: run {
            dropped++
            return listOf(SondeAdapter.Problem("an HFDL LPDU without a ground station id (1-127): not sent"))
        }
        val acId = ac.optIntOrNull("id")?.takeIf { it in 0..255 } ?: run {
            dropped++
            return listOf(SondeAdapter.Problem("an HFDL LPDU without an aircraft id (0-255): not sent"))
        }
        val out = mutableListOf<SondeAdapter.Out>()
        if (up && lastGsFrame != m.frame) {
            lastGsFrame = m.frame
            out += SondeAdapter.Record(GS_JSON_TYPE, gsRecord(gs, m, "uplink").toString())
        }
        val r = JSONObject()
        r.put("direction", if (down) "downlink" else "uplink")
        r.put("ac_id", acId)
        r.put("link_id", linkId(gs, m.freqKhz, acId))
        // the ICAO address: the PDU's own (logon request, confirm, resume, logoff) before what
        // dumphfdl learnt of the aircraft id from a logon it heard (its cache)
        val own = icao(l.optJSONObject("ac_info"))
        val cached = icao(ac.optJSONObject("ac_info"))
        when {
            own != null -> r.put("icao", own).put("icao_source", "pdu")
            cached != null -> r.put("icao", cached).put("icao_source", "cache")
        }
        if (acId in NO_ONE && !r.has("icao")) {
            // id 0 is every aircraft that has not logged on yet, 255 every aircraft (a broadcast):
            // without an address it is no one aircraft
            dropped++
            return out + SondeAdapter.Log("dumphfdl: an LPDU of aircraft id $acId without an ICAO address, not sent")
        }
        r.put("gs_id", gs)
        table?.station(gs)?.name?.takeIf { validName(it) }?.let { r.put("gs_name", it) }
        r.put("freq_khz", m.freqKhz)
        m.bitRate?.let { r.put("bit_rate", it) }
        m.slot?.let { r.put("slot", it) }
        val type = l.optJSONObject("type")?.optIntOrNull("id")
        val lpduType = type?.let { LPDU_TYPES[it] } ?: "other"
        r.put("lpdu_type", lpduType)
        if (lpduType == "logon_confirm" || lpduType == "logon_resume_confirm") {
            l.optIntOrNull("assigned_ac_id")?.takeIf { it in 1..255 }?.let { r.put("assigned_ac_id", it) }
        }
        if (down) levels(r, m)  // an uplink's levels are the ground station's, in its record
        var flight: String? = null
        l.optJSONObject("hfnpdu")?.let { n ->
            if (n.optBoolean("err", true)) return@let
            val nt = n.optJSONObject("type")?.optIntOrNull("id")
            val hfnpduType = nt?.let { HFNPDU_TYPES[it] } ?: "other"
            r.put("hfnpdu_type", hfnpduType)
            flight = flightId(n.opt("flight_id"))
            if (down && (hfnpduType == "performance_data" || hfnpduType == "frequency_data")) {
                position(n, hfnpduType, m)?.let { (lat, lon, time) ->
                    r.put("pos_lat", lat)
                    r.put("pos_lon", lon)
                    r.put("pos_time", ISO.format(time))
                    r.put("pos_age_s", (m.rxMs / 1000) - time.toEpochSecond())
                    r.put("pos_source", hfnpduType)
                }
            }
            if (hfnpduType == "enveloped_data") {
                // ACARS: its address fields only. The text, the sublabel, the MFI and whatever
                // libacars decoded of it (CPDLC, ADS-C...) never leave this function.
                n.optJSONObject("acars")?.let { a ->
                    if (a.optBoolean("err", true) || a.opt("crc_ok") != true) return@let
                    registration(a.opt("reg"))?.let { r.put("reg", it) }
                    flight = flight ?: flightId(a.opt("flight"))
                    acarsLabel(a.opt("label"))?.let { r.put("acars_label", it) }
                }
            }
        }
        flight?.let { r.put("flight", it) }
        r.put("rx_time_ms", m.rxMs)
        val who = listOfNotNull(r.optString("icao").ifEmpty { null }?.uppercase(Locale.US), flight).joinToString(" ")
            .ifEmpty { "aircraft $acId" }
        lastAircraft = "last: $who via ${table?.station(gs)?.name ?: "ground station $gs"} on ${m.freqKhz} kHz"
        out += SondeAdapter.Record(JSON_TYPE, r.toString())
        return out
    }

    /** A reported position, its date made from the PDU's time of day: null when it has none, or none that is real */
    private fun position(n: JSONObject, kind: String, m: Meta): Triple<Double, Double, ZonedDateTime>? {
        val pos = n.optJSONObject("pos") ?: return null
        val lat = number(pos, "lat") ?: return null
        val lon = number(pos, "lon") ?: return null
        if (lat !in -90.0..90.0 || lon !in -180.0..180.0 || (lat == 0.0 && lon == 0.0)) return null
        val t = n.optJSONObject(if (kind == "performance_data") "time" else "utc_time") ?: return null
        val hh = t.optIntOrNull("hour") ?: return null
        val mm = t.optIntOrNull("min") ?: return null
        val ss = t.optIntOrNull("sec") ?: return null
        if (hh !in 0..23 || mm !in 0..59 || ss !in 0..59) return null
        val time = positionTime(LocalTime.of(hh, mm, ss), m.rxMs) ?: return null
        return Triple(round6(lat), round6(lon), time)
    }

    companion object {
        const val JSON_TYPE = "hfdl"
        const val GS_JSON_TYPE = "hfdl_gs"
        const val AIRCRAFT = "Aircraft"
        const val GROUND_STATION = "Ground station"

        /** HFDL's frequencies: 2-30 MHz, in kHz */
        val FREQ_KHZ = 2_000..30_000
        val BIT_RATES = setOf(300, 600, 1200, 1800)
        /** dumphfdl's levels, dB of full scale: what is outside is not a level (a noise-free input gives inf) */
        val LEVEL_DB = -200.0..50.0
        /**
         * The aircraft ids that are no one aircraft: 0, an aircraft not logged on yet (a logon
         * request), and 255, every aircraft (dumphfdl's broadcast id). A record of either needs
         * its ICAO address.
         */
        val NO_ONE = setOf(0, 255)
        /** How far ahead of the reception a position's time may be (clocks a little apart) */
        const val MAX_AHEAD_S = 300L

        val LPDU_TYPES: Map<Int, String> = mapOf(
            0x0D to "unnumbered_data", 0x1D to "unnumbered_acked_data", 0x2F to "logon_denied", 0x3F to "logoff_request",
            0x4F to "logon_resume", 0x5F to "logon_resume_confirm", 0x8F to "logon_request", 0x9F to "logon_confirm",
            0xBF to "logon_request_dls",
        )
        val HFNPDU_TYPES: Map<Int, String> = mapOf(
            0xD0 to "system_table", 0xD1 to "performance_data", 0xD2 to "system_table_request", 0xD5 to "frequency_data",
            0xDE to "delayed_echo", 0xFF to "enveloped_data",
        )

        val AIRCRAFT_FIELDS: Map<String, Kind> = mapOf(
            "direction" to Kind.TEXT, "ac_id" to Kind.INT, "link_id" to Kind.TEXT, "icao" to Kind.TEXT,
            "icao_source" to Kind.TEXT, "gs_id" to Kind.INT, "gs_name" to Kind.TEXT, "freq_khz" to Kind.INT,
            "bit_rate" to Kind.INT, "slot" to Kind.TEXT, "lpdu_type" to Kind.TEXT, "hfnpdu_type" to Kind.TEXT,
            "assigned_ac_id" to Kind.INT, "sig_level_db" to Kind.NUMBER, "noise_level_db" to Kind.NUMBER,
            "snr_db" to Kind.NUMBER, "freq_skew_hz" to Kind.NUMBER, "flight" to Kind.TEXT, "reg" to Kind.TEXT,
            "acars_label" to Kind.TEXT, "pos_lat" to Kind.NUMBER, "pos_lon" to Kind.NUMBER, "pos_time" to Kind.TEXT,
            "pos_age_s" to Kind.INT, "pos_source" to Kind.TEXT, "rx_time_ms" to Kind.INT,
        )
        val GS_FIELDS: Map<String, Kind> = mapOf(
            "gs_id" to Kind.INT, "gs_name" to Kind.TEXT, "freq_khz" to Kind.INT, "heard_via" to Kind.TEXT,
            "bit_rate" to Kind.INT, "slot" to Kind.TEXT, "sig_level_db" to Kind.NUMBER, "noise_level_db" to Kind.NUMBER,
            "snr_db" to Kind.NUMBER, "freq_skew_hz" to Kind.NUMBER, "utc_sync" to Kind.BOOL,
            "active_freqs_khz" to Kind.INT_ARRAY, "systable_version" to Kind.INT, "gs_lat" to Kind.NUMBER,
            "gs_lon" to Kind.NUMBER, "rx_time_ms" to Kind.INT,
        )

        private val ICAO = Regex("^[0-9a-f]{6}$")
        private val LINK_ID = Regex("^[0-9a-f]{6}$")
        private val FLIGHT = Regex("^[A-Z0-9]{2,8}$")
        private val REG = Regex("^[A-Z0-9][A-Z0-9-]{0,6}$")
        private val LABEL = Regex("^[A-Z0-9_][A-Za-z0-9]$")
        private val GS_NAME = Regex("^[\\p{L}0-9 .,'()-]{1,64}$")
        private val ISO: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss'Z'", Locale.US)

        /**
         * Why [json], a record of [type], is outside the contract; null when it keeps to it: only
         * the contract's fields, of their JSON types, the required ones, values in their sets and
         * ranges, and its rules (the levels of a downlink only, a position whole).
         */
        fun problem(type: String, json: JSONObject): String? {
            val fields = when (type) {
                JSON_TYPE -> AIRCRAFT_FIELDS
                GS_JSON_TYPE -> GS_FIELDS
                else -> return "a record type the contract has not: $type"
            }
            for (k in json.keys()) {
                val kind = fields[k] ?: return "a field the contract has not: $k"
                val v = json.get(k)
                val ok = when (kind) {
                    Kind.TEXT -> v is String
                    Kind.BOOL -> v is Boolean
                    Kind.INT -> v is Int || v is Long
                    Kind.NUMBER -> v is Number && v.toDouble().isFinite()
                    Kind.INT_ARRAY -> v is JSONArray && (0 until v.length()).all { v.get(it) is Int }
                }
                if (!ok) return "$k is not a ${kind.name.lowercase()}"
            }
            val required = if (type == JSON_TYPE) listOf("direction", "ac_id", "link_id", "gs_id", "freq_khz", "lpdu_type", "rx_time_ms")
            else listOf("gs_id", "freq_khz", "heard_via", "rx_time_ms")
            for (k in required) if (!json.has(k)) return "no $k"
            if (json.getInt("gs_id") !in 1..127) return "gs_id ${json.getInt("gs_id")}"
            if (json.getInt("freq_khz") !in FREQ_KHZ) return "freq_khz ${json.getInt("freq_khz")}"
            if (json.has("bit_rate") && json.getInt("bit_rate") !in BIT_RATES) return "bit_rate ${json.getInt("bit_rate")}"
            if (json.has("slot") && json.getString("slot") !in setOf("single", "double")) return "slot ${json.getString("slot")}"
            if (json.has("gs_name") && !GS_NAME.matches(json.getString("gs_name"))) return "a gs_name of other characters"
            if (json.getLong("rx_time_ms") <= 0) return "rx_time_ms"
            val levels = listOf("sig_level_db", "noise_level_db", "snr_db").count { json.has(it) }
            if (levels != 0 && levels != 3) return "sig_level_db, noise_level_db and snr_db not together"
            if (type == GS_JSON_TYPE) {
                if (json.getString("heard_via") !in setOf("squitter", "uplink")) return "heard_via ${json.getString("heard_via")}"
                if (json.has("gs_lat") != json.has("gs_lon")) return "gs_lat and gs_lon not together"
                if (json.has("gs_lat") && (json.getDouble("gs_lat") !in -90.0..90.0 || json.getDouble("gs_lon") !in -180.0..180.0)) return "a ground station location out of range"
                val squitterOnly = listOf("utc_sync", "active_freqs_khz", "systable_version")
                if (json.getString("heard_via") != "squitter" && squitterOnly.any { json.has(it) }) return "a squitter's field in an uplink's record"
                json.optJSONArray("active_freqs_khz")?.let { a -> if ((0 until a.length()).any { a.getInt(it) !in FREQ_KHZ }) return "active_freqs_khz out of range" }
                return null
            }
            val dir = json.getString("direction")
            if (dir !in setOf("downlink", "uplink")) return "direction $dir"
            if (json.getInt("ac_id") !in 0..255) return "ac_id ${json.getInt("ac_id")}"
            if (!LINK_ID.matches(json.getString("link_id"))) return "link_id ${json.getString("link_id")}"
            if (json.getString("link_id") != linkId(json.getInt("gs_id"), json.getInt("freq_khz"), json.getInt("ac_id"))) return "a link_id not of its gs_id, freq_khz and ac_id"
            if (json.has("icao") != json.has("icao_source")) return "icao and icao_source not together"
            if (json.has("icao") && !ICAO.matches(json.getString("icao"))) return "icao ${json.getString("icao")}"
            if (json.has("icao_source") && json.getString("icao_source") !in setOf("pdu", "cache")) return "icao_source"
            if (json.getInt("ac_id") in NO_ONE && !json.has("icao")) return "aircraft id ${json.getInt("ac_id")} without an icao"
            if (json.getString("lpdu_type") !in LPDU_TYPES.values + "other") return "lpdu_type ${json.getString("lpdu_type")}"
            if (json.has("hfnpdu_type") && json.getString("hfnpdu_type") !in HFNPDU_TYPES.values + "other") return "hfnpdu_type"
            if (json.has("hfnpdu_type") && json.getString("lpdu_type") != "unnumbered_data" && json.getString("lpdu_type") != "unnumbered_acked_data") return "an hfnpdu_type in an LPDU that carries none"
            if (json.has("assigned_ac_id") && json.getInt("assigned_ac_id") !in 1..255) return "assigned_ac_id"
            if (dir == "uplink" && (levels != 0 || json.has("freq_skew_hz"))) return "levels in an uplink's aircraft record"
            if (json.has("flight") && !FLIGHT.matches(json.getString("flight"))) return "flight of other characters"
            if (json.has("reg") && !REG.matches(json.getString("reg"))) return "reg of other characters"
            if (json.has("acars_label") && json.getString("acars_label").length != 2) return "acars_label"
            if ((json.has("reg") || json.has("acars_label")) && json.optString("hfnpdu_type") != "enveloped_data") return "ACARS fields without ACARS"
            val pos = listOf("pos_lat", "pos_lon", "pos_time", "pos_age_s", "pos_source").count { json.has(it) }
            if (pos != 0 && pos != 5) return "a position not whole"
            if (pos == 5) {
                if (dir != "downlink") return "a position in an uplink"
                if (json.getDouble("pos_lat") !in -90.0..90.0 || json.getDouble("pos_lon") !in -180.0..180.0) return "a position out of range"
                if (json.getString("pos_source") !in setOf("performance_data", "frequency_data")) return "pos_source"
                if (json.getString("pos_source") != json.optString("hfnpdu_type")) return "pos_source not the PDU's"
                val t = try {
                    Instant.parse(json.getString("pos_time"))
                } catch (_: Exception) {
                    return "pos_time ${json.getString("pos_time")}"
                }
                if (!json.getString("pos_time").matches(Regex("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}Z$"))) return "pos_time's form"
                if (json.getLong("pos_age_s") != json.getLong("rx_time_ms") / 1000 - t.epochSecond) return "pos_age_s not of pos_time"
                if (json.getLong("pos_age_s") !in -MAX_AHEAD_S..86_400L) return "pos_age_s out of range"
            }
            return null
        }

        /**
         * The key of an aircraft known by its HFDL id alone: a 24-bit hash (FNV-1a, 32 bits, its low
         * 24) of "<gs_id>/<freq_khz>/<ac_id>", 6 lowercase hex digits. A ground station gives an
         * aircraft its id at logon, for that station and frequency; another aircraft may have it
         * after a logoff.
         */
        fun linkId(gs: Int, freqKhz: Int, acId: Int): String {
            var h = 0x811c9dc5.toInt()
            for (b in "$gs/$freqKhz/$acId".toByteArray(Charsets.US_ASCII)) {
                h = h xor (b.toInt() and 0xff)
                h *= 0x01000193
            }
            return String.format(Locale.US, "%06x", h and 0xffffff)
        }

        /**
         * The date of a position's time of day [t] (UTC), which an HFDL PDU sends without one: the
         * latest at most [MAX_AHEAD_S] after the reception [rxMs]. A time of day further ahead is
         * of the day before.
         */
        fun positionTime(t: LocalTime, rxMs: Long): ZonedDateTime? {
            if (rxMs <= 0) return null
            val rx = Instant.ofEpochMilli(rxMs).atZone(ZoneOffset.UTC)
            var d = rx.toLocalDate().atTime(t).atZone(ZoneOffset.UTC)
            if (d.toEpochSecond() > rx.toEpochSecond() + MAX_AHEAD_S) d = d.minusDays(1)
            return d
        }

        /** ACARS's 2-character label ("H1", "Q0"); "_d" for "_" and DEL, as ACARS writes it */
        fun acarsLabel(v: Any?): String? = (v as? String)?.replace('\u007f', 'd')?.takeIf { LABEL.matches(it) }

        /** dumphfdl's "%06X" ICAO address, lowercase; null for none or any other */
        fun icao(o: JSONObject?): String? {
            val v = o?.opt("icao") as? String ?: return null
            val s = v.lowercase(Locale.US)
            return s.takeIf { ICAO.matches(it) && it != "000000" && it != "ffffff" }
        }

        /** A flight id of letters and digits, spaces trimmed (HFDL sends six characters, ACARS up to eight) */
        fun flightId(v: Any?): String? = (v as? String)?.trim()?.uppercase(Locale.US)?.takeIf { FLIGHT.matches(it) }

        /** ACARS's 7-character registration, its leading dots (padding) taken off */
        fun registration(v: Any?): String? = (v as? String)?.trim()?.trimStart('.')?.uppercase(Locale.US)?.takeIf { REG.matches(it) }

        private fun gsId(o: JSONObject?): Int? {
            if (o == null || o.optString("type") != GROUND_STATION) return null
            return o.optIntOrNull("id")?.takeIf { it in 1..127 }
        }

        private fun validName(s: String) = GS_NAME.matches(s)

        /** A finite number of [o]'s [key]; null for none, a string ("inf", which dumphfdl may print unquoted) or NaN */
        private fun number(o: JSONObject, key: String): Double? = (o.opt(key) as? Number)?.toDouble()?.takeIf { it.isFinite() }

        private fun JSONObject.optIntOrNull(key: String): Int? {
            val v = opt(key) as? Number ?: return null
            val d = v.toDouble()
            return if (d.isFinite() && d == Math.floor(d) && d in -1e9..1e9) d.toInt() else null
        }

        private fun round6(v: Double) = Math.round(v * 1e6) / 1e6
        private fun round1(v: Double) = Math.round(v * 10) / 10.0
    }
}
