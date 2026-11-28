package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File

/**
 * The RADIOSONDE records of the decoders' real output held to the contract (the app's docs: the
 * RADIOSONDE JSON contract), every type kr-sonde decodes: as check.py uat-json does for UAT.
 * native/test/run-native-tests.sh leaves kr-sonde's lines of each run in native/build/host/work
 * (*.kr: the RS41 recording, the DFM one, and with SONDE_SAMPLES mixA.kr and mixB.kr, all seven
 * types at once); each line goes through SondeAdapter, and each record must have only the
 * contract's fields, of their JSON types, the required ones, the pairs together, and values in
 * the contract's sets and ranges. Skipped without the PC build (kr.hostdir), as EndToEndTest.
 */
class SondeContractTest {
    private val work: File? = System.getProperty("kr.hostdir")?.let { File(it, "work") }?.takeIf { it.isDirectory }

    private enum class Kind { TEXT, INT, NUMBER, BOOL }

    private val kinds: Map<String, Kind> = mapOf(
        "serial" to Kind.TEXT, "serial_derived" to Kind.BOOL, "type" to Kind.TEXT, "subtype" to Kind.TEXT,
        "decoder" to Kind.TEXT, "freq_hz" to Kind.INT, "snr_db" to Kind.NUMBER, "frame" to Kind.INT,
        "datetime" to Kind.TEXT, "datetime_ref" to Kind.TEXT, "lat" to Kind.NUMBER, "lon" to Kind.NUMBER,
        "alt_m" to Kind.NUMBER, "position_ref" to Kind.TEXT, "vel_h_ms" to Kind.NUMBER, "vel_v_ms" to Kind.NUMBER,
        "heading_deg" to Kind.NUMBER, "temp_c" to Kind.NUMBER, "humidity_pct" to Kind.NUMBER,
        "pressure_hpa" to Kind.NUMBER, "sats" to Kind.INT, "batt_v" to Kind.NUMBER, "burst_timer_s" to Kind.INT,
        "encrypted" to Kind.BOOL, "tx_freq_khz" to Kind.INT,
    )

    private val types = setOf("RS41", "DFM", "M10", "M20", "IMET4", "IMET54", "MTS01")

    /** Why [r] is outside the contract, or null */
    /**
     * The contract's datetime, checked here on its own rather than with SondeAdapter.validDatetime,
     * the code under test: a date from 2000 on that java.time parses (on the calendar; second 60
     * is a leap second's), or a time of day.
     */
    private fun realDatetime(t: String): Boolean {
        Regex("^(\\d{4}-\\d{2}-\\d{2})T(\\d{2}):(\\d{2}):(\\d{2})(\\.\\d+)?Z$").matchEntire(t)?.let { m ->
            val date = try { java.time.LocalDate.parse(m.groupValues[1]) } catch (_: java.time.format.DateTimeParseException) { return false }
            val (h, mi, sec) = m.groupValues.subList(2, 5).map { it.toInt() }
            return date.year >= 2000 && h < 24 && mi < 60 && sec <= 60
        }
        val m = Regex("^(\\d{2}):(\\d{2}):(\\d{2})(\\.\\d+)?Z$").matchEntire(t) ?: return false
        val (h, mi, sec) = m.groupValues.subList(1, 4).map { it.toInt() }
        return h < 24 && mi < 60 && sec <= 60
    }

    private fun problem(r: JSONObject): String? {
        for (k in r.keys()) {
            val kind = kinds[k] ?: return "a field the contract has not: $k"
            val v = r.get(k)
            val ok = when (kind) {
                Kind.TEXT -> v is String
                Kind.BOOL -> v is Boolean
                Kind.INT -> v is Int || v is Long
                Kind.NUMBER -> v is Number && v.toDouble().isFinite()
            }
            if (!ok) return "$k is not a ${kind.name.lowercase()}: $v"
        }
        assertEquals("the contract's fields and the adapter's", SondeAdapter.FIELDS, kinds.keys)
        for (k in listOf("serial", "type", "decoder", "freq_hz", "snr_db")) if (!r.has(k)) return "no $k"
        if (r.getString("serial").isBlank()) return "an empty serial"
        if (r.getString("type") !in types) return "type ${r.getString("type")}"
        if (r.has("datetime") != r.has("datetime_ref")) return "datetime and datetime_ref not together"
        if (r.has("alt_m") != r.has("position_ref")) return "alt_m and position_ref not together"
        if (r.has("lat") != r.has("lon")) return "lat and lon not together"
        if (r.optString("datetime_ref", "GPS") !in setOf("GPS", "UTC")) return "datetime_ref ${r.getString("datetime_ref")}"
        if (r.optString("position_ref", "GPS") !in setOf("GPS", "MSL")) return "position_ref ${r.getString("position_ref")}"
        if (r.has("datetime") && !realDatetime(r.getString("datetime"))) return "datetime ${r.getString("datetime")}"
        if (r.getLong("freq_hz") !in SondeAdapter.FREQ_HZ) return "freq_hz ${r.getLong("freq_hz")}"
        if (r.getDouble("snr_db") < 0) return "snr_db below 0"
        if (r.has("sats") && r.getInt("sats") < 0) return "sats below 0"
        if (r.has("lat") && (r.getDouble("lat") !in -90.0..90.0 || r.getDouble("lon") !in -180.0..180.0)) return "a position out of range"
        if (r.has("heading_deg") && r.getDouble("heading_deg") !in 0.0..360.0) return "heading_deg out of range"
        if (r.has("serial_derived") != (r.getString("type") == "IMET4")) return "serial_derived for a type other than the iMet-4, or none for one"
        if (r.has("serial_derived") && (!r.getBoolean("serial_derived") || !r.getString("serial").startsWith("IMET4-"))) return "an iMet-4's name"
        if (r.getString("type") == "M10" && r.has("humidity_pct")) return "an M10's humidity, which m10m20mod does not measure"
        return null
    }

    @Test fun everyRecordOfTheDecodersRealOutputIsInTheContract() {
        assumeTrue("no PC build of the native parts and its runs (kr.hostdir/work)", work != null)
        val files = work!!.listFiles { f -> f.name.endsWith(".kr") }!!.sortedBy { it.name }
        assumeTrue("no kr-sonde runs in ${work.path}", files.isNotEmpty())
        val seen = mutableMapOf<String, Int>()
        var records = 0
        for (f in files) {
            // a fixed clock, as the iMet-4's name takes its date from it
            val adapter = SondeAdapter(imets = SondeAdapter.ImetNames(), now = { 1_795_000_000_000L })
            f.forEachLine { line ->
                for (out in adapter.adapt(line)) {
                    if (out !is SondeAdapter.Record) continue
                    assertEquals(SondeAdapter.JSON_TYPE, out.jsonType)
                    val r = JSONObject(out.json)
                    problem(r)?.let { throw AssertionError("${f.name}: $it: ${out.json}") }
                    records++
                    seen.merge(r.getString("type"), 1, Int::plus)
                }
            }
        }
        println("SondeContractTest: $records records of ${files.size} runs, $seen")
        // the RS41 recording is in every run of the native tests; the samples' mixes hold all seven
        assertTrue("no RS41 records in ${files.map { it.name }}", (seen["RS41"] ?: 0) > 0)
        if (File(work, "mixA.kr").isFile && File(work, "mixB.kr").isFile) assertEquals(types, seen.keys)
    }
}
