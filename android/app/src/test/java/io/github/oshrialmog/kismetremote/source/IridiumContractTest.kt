package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File

/**
 * The Iridium records of the decoder's real output held to the contract (the app's docs: the
 * Iridium JSON contract), as SondeContractTest does for radiosondes. kr.iridiumdir holds
 * iridium-sniffer's --kr-json output of the PC build on recordings (*.kr.jsonl: run-native-tests.sh
 * with IRIDIUM_SAMPLES, or a directory given as kr.iridiumdir); each line goes through
 * IridiumAdapter on a clock the lines' own times drive, and each record must have only the
 * contract's fields, of their JSON types, the required ones, the pairs together, and values in the
 * contract's sets and ranges, checked here on their own rather than with IridiumAdapter.problem,
 * the code under test. Skipped without such a directory.
 */
class IridiumContractTest {
    private val dir: File? = System.getProperty("kr.iridiumdir")?.let { File(it) }?.takeIf { it.isDirectory }

    private enum class Kind { TEXT, INT, NUMBER, BOOL }

    private val kinds: Map<String, Map<String, Kind>> = mapOf(
        "satcom" to mapOf(
            "link" to Kind.TEXT, "registration" to Kind.TEXT, "direction" to Kind.TEXT, "flight" to Kind.TEXT,
            "label" to Kind.TEXT, "mode" to Kind.TEXT, "block_id" to Kind.TEXT, "more" to Kind.BOOL,
            "freq_khz" to Kind.INT, "level_db" to Kind.NUMBER,
        ),
        "iridium_sat" to mapOf(
            "sat_id" to Kind.INT, "beam_id" to Kind.INT, "source" to Kind.TEXT, "frames" to Kind.INT,
            "freq_khz" to Kind.INT, "level_db" to Kind.NUMBER, "lat" to Kind.NUMBER, "lon" to Kind.NUMBER, "alt_km" to Kind.INT,
        ),
        "iridium_activity" to mapOf(
            "interval_s" to Kind.INT, "center_khz" to Kind.INT, "span_khz" to Kind.INT, "bursts_dl" to Kind.INT,
            "bursts_ul" to Kind.INT, "bursts_other" to Kind.INT, "ul_level_db_max" to Kind.NUMBER,
            "ul_level_db_mean" to Kind.NUMBER, "dl_level_db_max" to Kind.NUMBER, "ira" to Kind.INT, "ibc" to Kind.INT,
            "acars" to Kind.INT, "satellites" to Kind.INT,
        ),
    )

    private val required: Map<String, Set<String>> = mapOf(
        "satcom" to setOf("link", "registration", "direction", "label", "mode", "more", "freq_khz", "level_db"),
        "iridium_sat" to setOf("sat_id", "beam_id", "source", "frames", "freq_khz", "level_db"),
        "iridium_activity" to setOf("interval_s", "bursts_dl", "bursts_ul", "bursts_other", "ira", "ibc", "acars", "satellites"),
    )

    private fun kindOf(v: Any): Kind? = when (v) {
        is String -> Kind.TEXT
        is Boolean -> Kind.BOOL
        is Int, is Long -> Kind.INT
        is Number -> Kind.NUMBER
        else -> null
    }

    /** Why [o], a record of [type], is outside the contract; null when it is not */
    private fun outside(type: String, o: JSONObject): String? {
        val fields = kinds[type] ?: return "the type $type"
        for (k in o.keys()) {
            val want = fields[k] ?: return "the field $k"
            val got = kindOf(o.get(k)) ?: return "$k of no JSON kind"
            if (got != want && !(want == Kind.NUMBER && got == Kind.INT)) return "$k is $got, not $want"
        }
        required.getValue(type).firstOrNull { !o.has(it) }?.let { return "no $it" }
        fun int(k: String) = o.getLong(k)
        fun num(k: String) = o.getDouble(k)
        val band = 1_615_964L..1_626_536L
        when (type) {
            "satcom" -> {
                if (o.getString("link") != "iridium") return "link"
                if (!Regex("^[A-Z0-9][A-Z0-9-]{0,6}$").matches(o.getString("registration"))) return "registration"
                val dir = o.getString("direction")
                if (dir != "air_to_ground" && dir != "ground_to_air") return "direction"
                if (o.has("flight") && (dir != "air_to_ground" || !Regex("^[A-Z0-9]{2,6}$").matches(o.getString("flight")))) return "flight"
                if (o.getString("label").length != 2 || o.getString("label").any { it.code !in 0x21..0x7E }) return "label"
                if (o.getString("mode").length != 1) return "mode"
                if (o.has("block_id") && (o.getString("block_id").length != 1 || o.getString("block_id")[0].code !in 0x21..0x7E)) return "block_id"
                if (int("freq_khz") !in band) return "freq_khz"
                if (num("level_db") !in -200.0..200.0) return "level_db"
            }
            "iridium_sat" -> {
                if (int("sat_id") !in 0L..127L) return "sat_id"
                if (int("beam_id") !in 1L..48L) return "beam_id"
                val source = o.getString("source")
                if (source != "ira" && source != "ibc") return "source"
                if (int("frames") < 1) return "frames"
                if (int("freq_khz") !in band) return "freq_khz"
                val pos = listOf("lat", "lon", "alt_km").count { o.has(it) }
                if (pos != 0 && pos != 3) return "lat, lon and alt_km not together"
                if (pos == 3) {
                    if (source != "ira") return "a position from a broadcast"
                    if (num("lat") !in -90.0..90.0 || num("lon") !in -180.0..180.0 || int("alt_km") !in 500L..1500L) return "position"
                }
            }
            "iridium_activity" -> {
                if (int("interval_s") !in 1L..86_400L) return "interval_s"
                if (o.has("center_khz") != o.has("span_khz")) return "center_khz and span_khz not together"
                if (o.has("ul_level_db_max") != (int("bursts_ul") > 0) || o.has("ul_level_db_mean") != (int("bursts_ul") > 0)) return "uplink levels"
                if (o.has("dl_level_db_max") != (int("bursts_dl") > 0)) return "downlink level"
                if (int("satellites") !in 0L..128L) return "satellites"
                for (k in listOf("bursts_dl", "bursts_ul", "bursts_other", "ira", "ibc", "acars")) if (int(k) < 0) return k
            }
        }
        return null
    }

    /** What must never be in any record: the test recording's TMSI, the ACARS text, its message number */
    private val never = listOf("7E570001", "7e570001", "2119630849", "TEST TEXT", "NEVER SENT", "M01A", "tmsi", "text", "msg", "payload", "voc")

    @Test fun everyRecordOfTheDecodersOutputHoldsToTheContract() {
        assumeTrue("no kr.iridiumdir", dir != null)
        val files = dir!!.listFiles { f -> f.name.endsWith(".kr.jsonl") }?.sortedBy { it.name } ?: emptyList()
        assumeTrue("no *.kr.jsonl in $dir", files.isNotEmpty())
        for (f in files) {
            // the clock starts at the first line's time: the start line has none
            var clock = f.readLines().firstNotNullOfOrNull { l ->
                try { JSONObject(l).optLong("t_ms", -1).takeIf { it >= 0 } } catch (_: Exception) { null }
            } ?: 0L
            val a = IridiumAdapter(now = { clock })
            val out = mutableListOf<SondeAdapter.Out>()
            var lines = 0
            val kinds = sortedMapOf<String, Int>()
            for (line in f.readLines()) {
                lines++
                val o = try { JSONObject(line) } catch (_: Exception) { null }
                o?.optString("kr")?.let { kinds[it] = (kinds[it] ?: 0) + 1 }
                // the decoder's own time drives the adapter's clock: a recording decodes faster than real time
                o?.optLong("t_ms", -1)?.takeIf { it >= 0 }?.let { clock = it }
                out += a.adapt(line)
            }
            out += a.flush()
            val records = out.filterIsInstance<SondeAdapter.Record>()
            val problems = out.filterIsInstance<SondeAdapter.Problem>()
            assertEquals("${f.name}: ${problems.map { it.text }}", 0, problems.size)
            assertEquals("${f.name}: lines refused", 0L, a.refused)
            for (r in records) {
                val o = JSONObject(r.json)
                outside(r.jsonType, o)?.let { throw AssertionError("${f.name}: ${r.jsonType} ${r.json}: $it") }
                for (n in never) assertTrue("${f.name}: ${r.json} holds $n", !r.json.contains(n))
            }
            // the records, for the contract's examples: build/iridium-records/<name>.jsonl
            File("build/iridium-records").apply { mkdirs() }.resolve(f.name.removeSuffix(".kr.jsonl") + ".jsonl")
                .writeText(records.joinToString("") { "{\"type\":\"${it.jsonType}\",\"json\":${it.json}}\n" })
            val satcom = records.filter { it.jsonType == IridiumAdapter.SATCOM_TYPE }
            val sats = records.filter { it.jsonType == IridiumAdapter.SAT_TYPE }
            val act = records.filter { it.jsonType == IridiumAdapter.ACTIVITY_TYPE }
            val satFrames = sats.sumOf { JSONObject(it.json).getLong("frames") }
            println(
                "IRIDIUM ${f.name}: $lines lines $kinds -> ${records.size} records: ${satcom.size} satcom " +
                    "(${satcom.map { JSONObject(it.json).let { o -> o.getString("registration") + "/" + o.getString("direction") } }.groupingBy { it }.eachCount()}), " +
                    "${sats.size} iridium_sat ($satFrames frames, sats ${sats.map { JSONObject(it.json).getInt("sat_id") }.toSortedSet()}), " +
                    "${act.size} iridium_activity; ignored ${a.ignored}",
            )
        }
    }
}
