package io.github.oshrialmog.kismetremote.source

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.time.LocalTime

/**
 * HfdlAdapter on dumphfdl's real output: lines dumphfdl 1.7.0 (native/hfdl, built for the PC)
 * printed for a conducted test signal of TEST identities (ICAO F0F0F1, flights TST001 and TST002,
 * registration .TEST01, positions within a degree of 0N 0E): three passes of nine frames, two
 * squitters, a logon request and its confirm, performance data, frequency data, an ACARS message
 * whose text must never be sent, performance data of an aircraft whose logon was not heard, and
 * an uplink (resources/hfdl/dumphfdl-test-signal.jsonl); and the same signal without any noise,
 * which dumphfdl decodes with levels that are not levels and a CRC error
 * (dumphfdl-test-signal-nonoise.jsonl). Each record is checked against the contract here, by
 * this test's own reading of it, not by HfdlAdapter.problem alone.
 */
class HfdlAdapterTest {
    private fun resource(name: String): String =
        javaClass.classLoader!!.getResource("hfdl/$name")!!.readText()

    private val table = HfdlSystemTable.parse(resource("systable-part.conf"))

    private data class Rec(val type: String, val json: JSONObject)

    private fun run(lines: List<String>, adapter: HfdlAdapter = HfdlAdapter(table)): Pair<List<Rec>, List<SondeAdapter.Out>> {
        val outs = lines.flatMap { adapter.adapt(it) }
        val recs = outs.filterIsInstance<SondeAdapter.Record>().map { Rec(it.jsonType, JSONObject(it.json)) }
        return recs to outs
    }

    /** The contract's rules, as this test reads them: only its fields, of their types, the required ones */
    private fun contractProblem(r: Rec): String? {
        val aircraft = mapOf(
            "direction" to "s", "ac_id" to "i", "link_id" to "s", "icao" to "s", "icao_source" to "s", "gs_id" to "i",
            "gs_name" to "s", "freq_khz" to "i", "bit_rate" to "i", "slot" to "s", "lpdu_type" to "s", "hfnpdu_type" to "s",
            "assigned_ac_id" to "i", "sig_level_db" to "n", "noise_level_db" to "n", "snr_db" to "n", "freq_skew_hz" to "n",
            "flight" to "s", "reg" to "s", "acars_label" to "s", "pos_lat" to "n", "pos_lon" to "n", "pos_time" to "s",
            "pos_age_s" to "i", "pos_source" to "s", "rx_time_ms" to "i",
        )
        val gs = mapOf(
            "gs_id" to "i", "gs_name" to "s", "freq_khz" to "i", "heard_via" to "s", "bit_rate" to "i", "slot" to "s",
            "sig_level_db" to "n", "noise_level_db" to "n", "snr_db" to "n", "freq_skew_hz" to "n", "utc_sync" to "b",
            "active_freqs_khz" to "a", "systable_version" to "i", "gs_lat" to "n", "gs_lon" to "n", "rx_time_ms" to "i",
        )
        val fields = if (r.type == "hfdl") aircraft else if (r.type == "hfdl_gs") gs else return "type ${r.type}"
        for (k in r.json.keys()) {
            val v = r.json.get(k)
            val ok = when (fields[k] ?: return "field $k") {
                "s" -> v is String
                "i" -> v is Int || v is Long
                "n" -> v is Number && v.toDouble().isFinite()
                "b" -> v is Boolean
                else -> v is JSONArray
            }
            if (!ok) return "type of $k"
        }
        val required = if (r.type == "hfdl") listOf("direction", "ac_id", "link_id", "gs_id", "freq_khz", "lpdu_type", "rx_time_ms")
        else listOf("gs_id", "freq_khz", "heard_via", "rx_time_ms")
        for (k in required) if (!r.json.has(k)) return "no $k"
        return null
    }

    @Test fun theTestSignalsDecodes() {
        val lines = resource("dumphfdl-test-signal.jsonl").lines().filter { it.isNotBlank() }
        assertEquals("27 PDUs: 3 passes of 9", 27, lines.size)
        val adapter = HfdlAdapter(table)
        val (recs, outs) = run(lines, adapter)
        assertEquals(27L, adapter.pdus)
        assertEquals(0L, adapter.dropped)
        assertTrue(outs.none { it is SondeAdapter.Problem })
        // per pass: the squitters of 15 and 7, and 15's two uplinks (the logon confirm, the echo)
        val gs = recs.filter { it.type == "hfdl_gs" }
        val ac = recs.filter { it.type == "hfdl" }
        assertEquals(12, gs.size)
        assertEquals(21, ac.size)
        for (r in recs) {
            assertNull("${r.json}", contractProblem(r))
            assertNull("${r.json}", HfdlAdapter.problem(r.type, r.json))
        }
        // never the ACARS text, nor any of dumphfdl's fields the contract has not
        for (r in recs) {
            val s = r.json.toString()
            for (bad in listOf("TEST TEXT", "MUST NOT FORWARD", "msg_text", "msg_num", "pdu_stats", "gs_status", "freq_data")) {
                assertFalse("$bad in $s", s.contains(bad))
            }
        }
        for (o in outs) if (o is SondeAdapter.Log) assertFalse(o.text, o.text.contains("TEST TEXT"))

        // the squitters: the ground station, its location from the system table, its own status
        val sq = gs.filter { it.json.getString("heard_via") == "squitter" }
        assertEquals(6, sq.size)
        val bahrain = sq.first { it.json.getInt("gs_id") == 15 }.json
        assertEquals("Al Muharraq, Bahrain", bahrain.getString("gs_name"))
        assertEquals(8885, bahrain.getInt("freq_khz"))
        assertEquals(600, bahrain.getInt("bit_rate"))
        assertEquals("single", bahrain.getString("slot"))
        assertEquals(26.308529, bahrain.getDouble("gs_lat"), 1e-9)
        assertEquals(50.472318, bahrain.getDouble("gs_lon"), 1e-9)
        assertEquals(true, bahrain.getBoolean("utc_sync"))
        assertEquals(listOf(8885), bahrain.getJSONArray("active_freqs_khz").toList())
        assertEquals(52, bahrain.getInt("systable_version"))
        assertTrue(bahrain.getDouble("snr_db") > 10)
        val shannon = sq.first { it.json.getInt("gs_id") == 7 }.json
        assertEquals(8942, shannon.getInt("freq_khz"))
        assertEquals(listOf(8942), shannon.getJSONArray("active_freqs_khz").toList())
        // an uplink to several aircraft would be one record: here one aircraft an uplink
        val upl = gs.filter { it.json.getString("heard_via") == "uplink" }
        assertEquals(6, upl.size)
        assertTrue(upl.all { !it.json.has("utc_sync") && it.json.getInt("gs_id") == 15 })

        // the logon request: aircraft id 0 and its ICAO address, in the PDU itself
        val req = ac.first { it.json.getString("lpdu_type") == "logon_request" }.json
        assertEquals("downlink", req.getString("direction"))
        assertEquals(0, req.getInt("ac_id"))
        assertEquals("f0f0f1", req.getString("icao"))
        assertEquals("pdu", req.getString("icao_source"))
        assertTrue(req.has("snr_db"))
        // its confirm: an uplink, no levels of the aircraft's, the id it was given
        val conf = ac.first { it.json.getString("lpdu_type") == "logon_confirm" }.json
        assertEquals("uplink", conf.getString("direction"))
        assertEquals(33, conf.getInt("ac_id"))
        assertEquals(33, conf.getInt("assigned_ac_id"))
        assertEquals("f0f0f1", conf.getString("icao"))
        assertFalse(conf.has("sig_level_db") || conf.has("snr_db") || conf.has("freq_skew_hz"))
        // performance data: the flight and a position with its own time, the address from the logon
        val perf = ac.first { it.json.optString("flight") == "TST001" && it.json.optString("hfnpdu_type") == "performance_data" }.json
        assertEquals("f0f0f1", perf.getString("icao"))
        assertEquals("cache", perf.getString("icao_source"))
        assertEquals(0.249939, perf.getDouble("pos_lat"), 1e-9)
        assertEquals(0.399972, perf.getDouble("pos_lon"), 1e-9)
        assertTrue(perf.getString("pos_time").endsWith("T10:20:00Z"))
        assertEquals("performance_data", perf.getString("pos_source"))
        assertEquals(1200, perf.getInt("bit_rate"))
        val fd = ac.first { it.json.optString("hfnpdu_type") == "frequency_data" }.json
        assertTrue(fd.getString("pos_time").endsWith("T10:21:00Z"))
        assertEquals("frequency_data", fd.getString("pos_source"))
        // ACARS: its registration (padding off), flight and label, nothing else
        val acars = ac.first { it.json.optString("hfnpdu_type") == "enveloped_data" }.json
        assertEquals("TEST01", acars.getString("reg"))
        assertEquals("TST001", acars.getString("flight"))
        assertEquals("Q0", acars.getString("acars_label"))
        assertEquals("double", acars.getString("slot"))
        assertFalse(acars.has("pos_lat"))
        // an aircraft whose logon was not heard: its HFDL id and the link's key only
        val tst2 = ac.first { it.json.optString("flight") == "TST002" }.json
        assertFalse(tst2.has("icao"))
        assertEquals(43, tst2.getInt("ac_id"))
        assertEquals(HfdlAdapter.linkId(7, 8942, 43), tst2.getString("link_id"))
        assertEquals("Shannon, Ireland", tst2.getString("gs_name"))
        assertEquals(-0.30, tst2.getDouble("pos_lat"), 1e-3)
        // the last aircraft for the card
        assertTrue(adapter.lastAircraft!!.startsWith("last: "))
        val one = HfdlAdapter(table)
        one.adapt(lines.first { it.contains("Logon request") })
        assertEquals("last: F0F0F1 via Al Muharraq, Bahrain on 8885 kHz", one.lastAircraft)

        // the records as the contract's examples take them (contract-examples.jsonl), for the report
        File("build").takeIf { it.isDirectory }?.let { b ->
            File(b, "hfdl-records.jsonl").writeText(recs.joinToString("") { "{\"type\":\"${it.type}\",\"json\":${it.json}}\n" })
        }
    }

    /**
     * The same signal with no noise at all: dumphfdl's levels are then not levels (173 dB, 550 dB:
     * its AGC on an input of nothing), and one frame failed its CRC. The records go without the
     * levels; the CRC error goes nowhere.
     */
    @Test fun noLevelsThatAreNotLevels() {
        val lines = resource("dumphfdl-test-signal-nonoise.jsonl").lines().filter { it.isNotBlank() }
        val adapter = HfdlAdapter(table)
        val (recs, _) = run(lines, adapter)
        assertTrue(lines.any { it.contains("\"err\":true") })
        assertTrue(adapter.dropped >= 1)
        for (r in recs) {
            assertNull(contractProblem(r))
            assertNull(HfdlAdapter.problem(r.type, r.json))
            val sig = r.json.optDouble("sig_level_db", -100.0)
            assertTrue("$sig", sig <= 50.0)
        }
        assertTrue(recs.isNotEmpty())
    }

    /** What dumphfdl may print, or a broken or hostile line: never a record outside the contract, never the content */
    @Test fun hostileLines() {
        val base = resource("dumphfdl-test-signal.jsonl").lines().first { it.contains("Enveloped data") }
        fun with(f: (JSONObject) -> Unit): String = JSONObject(base).also(f).toString()
        fun acarsOf(o: JSONObject) = o.getJSONObject("hfdl").getJSONObject("lpdu").getJSONObject("hfnpdu").getJSONObject("acars")
        fun lpduOf(o: JSONObject) = o.getJSONObject("hfdl").getJSONObject("lpdu")
        val cases: List<Pair<String, (List<Rec>, List<SondeAdapter.Out>) -> Unit>> = listOf(
            "not json" to { r, o -> assertTrue(r.isEmpty()); assertTrue(o.single() is SondeAdapter.Log) },
            "{\"hfdl\":{\"freq\":inf,\"t\":{\"sec\":1,\"usec\":0}}}" to { r, _ -> assertTrue(r.isEmpty()) },
            // dumphfdl prints a level it cannot take the log of as a bare inf: the record goes without levels
            base.replace(Regex("\"sig_level\":[-0-9.]+"), "\"sig_level\":inf") to { r, _ ->
                assertEquals(1, r.size)
                assertFalse(r[0].json.has("sig_level_db"))
                assertFalse(r[0].json.has("snr_db"))
            },
            // text where a registration, flight or label is: not sent
            with { acarsOf(it).put("reg", "HELLO WORLD").put("flight", "DROP TABLE").put("label", "<b") } to { r, _ ->
                assertEquals(1, r.size)
                assertFalse(r[0].json.has("reg") || r[0].json.has("flight") || r[0].json.has("acars_label"))
            },
            // the ACARS CRC failed: none of its fields
            with { acarsOf(it).put("crc_ok", false) } to { r, _ -> assertFalse(r.single().json.has("reg")) },
            // CPDLC/ADS-C content libacars decoded: never in the record
            with { acarsOf(it).put("arinc622", JSONObject().put("cpdlc", JSONObject().put("msg", "CLIMB TO FL350"))) } to { r, _ ->
                assertFalse(r.single().json.toString().contains("CLIMB"))
            },
            // a field the contract has not, at the top: not copied
            with { lpduOf(it).put("secret", "x") } to { r, _ -> assertFalse(r.single().json.has("secret")) },
            // an ICAO address that is not one: no icao
            with { lpduOf(it).getJSONObject("src").put("ac_info", JSONObject().put("icao", "ZZZZZZ")) } to { r, _ ->
                assertFalse(r.single().json.has("icao"))
            },
            // a ground station id out of range: not sent, said why
            with { lpduOf(it).getJSONObject("dst").put("id", 300) } to { r, o ->
                assertTrue(r.isEmpty())
                assertTrue(o.any { it is SondeAdapter.Problem })
            },
            // an aircraft id out of range
            with { lpduOf(it).getJSONObject("src").put("id", 999) } to { r, _ -> assertTrue(r.isEmpty()) },
            // neither end an aircraft
            with { lpduOf(it).getJSONObject("src").put("type", "Ground station") } to { r, _ -> assertTrue(r.isEmpty()) },
            // a CRC error
            with { lpduOf(it).put("err", true) } to { r, _ -> assertTrue(r.isEmpty()) },
            // a frequency outside HF
            with { it.getJSONObject("hfdl").put("freq", 1090000000) } to { r, _ -> assertTrue(r.isEmpty()) },
            // no time
            with { it.getJSONObject("hfdl").remove("t") } to { r, _ -> assertTrue(r.isEmpty()) },
            // an unknown rate and slot: left out
            with { it.getJSONObject("hfdl").put("bit_rate", 9600).put("slot", "X") } to { r, _ ->
                assertFalse(r.single().json.has("bit_rate") || r.single().json.has("slot"))
            },
        )
        for ((line, check) in cases) {
            val adapter = HfdlAdapter(table)
            val outs = adapter.adapt(line)
            val recs = outs.filterIsInstance<SondeAdapter.Record>().map { Rec(it.jsonType, JSONObject(it.json)) }
            for (r in recs) {
                assertNull(contractProblem(r))
                assertNull(HfdlAdapter.problem(r.type, r.json))
                assertFalse(r.json.toString().contains("TEST TEXT"))
            }
            for (o in outs) {
                val text = when (o) {
                    is SondeAdapter.Log -> o.text
                    is SondeAdapter.Problem -> o.text
                    else -> ""
                }
                assertFalse("a decoder line in the log: $text", text.contains("TEST TEXT") || text.contains("{\"hfdl\""))
            }
            check(recs, outs)
        }
    }

    /**
     * Aircraft ids 0 (not logged on) and 255 (every aircraft: a broadcast) without an ICAO address
     * are no one aircraft: no aircraft record, which a consumer would key by link_id as a phantom
     * one a ground station and frequency. An uplink's ground station is still heard.
     */
    @Test fun noOneAircraft() {
        val confirm = resource("dumphfdl-test-signal.jsonl").lines().first { it.contains("Logon confirm") }
        for (id in listOf(0, 255)) {
            val o = JSONObject(confirm)
            val l = o.getJSONObject("hfdl").getJSONObject("lpdu")
            l.remove("ac_info")
            l.getJSONObject("dst").put("id", id).remove("ac_info")
            val (recs, outs) = run(listOf(o.toString()))
            assertEquals("aircraft id $id", listOf("hfdl_gs"), recs.map { it.type })
            assertTrue(outs.any { it is SondeAdapter.Log && it.text.contains("aircraft id $id without an ICAO address") })
            // with its address, it is that aircraft
            l.put("ac_info", JSONObject().put("icao", "F0F0F1"))
            assertEquals(listOf("hfdl_gs", "hfdl"), run(listOf(o.toString())).first.map { it.type })
        }
        // and the contract's own check refuses such a record
        val r = JSONObject().put("direction", "uplink").put("ac_id", 255).put("link_id", HfdlAdapter.linkId(15, 8885, 255))
            .put("gs_id", 15).put("freq_khz", 8885).put("lpdu_type", "unnumbered_data").put("rx_time_ms", 1_797_240_829_518L)
        assertEquals("aircraft id 255 without an icao", HfdlAdapter.problem("hfdl", r))
        assertNull(HfdlAdapter.problem("hfdl", r.put("icao", "f0f0f1").put("icao_source", "pdu")))
    }

    /** Positions: out of range, 0,0, a time of day not a time, are not sent; the rest with the right date */
    @Test fun positions() {
        val perf = resource("dumphfdl-test-signal.jsonl").lines().first { it.contains("Performance data") && it.contains("TST001") }
        fun pos(lat: Double, lon: Double, hour: Int = 10): JSONObject? {
            val o = JSONObject(perf)
            val n = o.getJSONObject("hfdl").getJSONObject("lpdu").getJSONObject("hfnpdu")
            n.put("pos", JSONObject().put("lat", lat).put("lon", lon))
            n.getJSONObject("time").put("hour", hour)
            return HfdlAdapter(table).adapt(o.toString()).filterIsInstance<SondeAdapter.Record>().single().let { JSONObject(it.json) }
        }
        assertTrue(pos(0.5, -0.5)!!.has("pos_lat"))
        assertFalse(pos(91.0, 0.5)!!.has("pos_lat"))
        assertFalse(pos(0.5, 181.0)!!.has("pos_lat"))
        assertFalse(pos(0.0, 0.0)!!.has("pos_lat"))
        assertFalse(pos(0.5, 0.5, hour = 24)!!.has("pos_lat"))
        // a time of day after the reception's (beyond 5 min): the day before
        val rx = 1_797_239_498_000L  // 2026-12-14T09:11:38Z
        assertEquals("2026-12-14T09:10Z", HfdlAdapter.positionTime(LocalTime.of(9, 10), rx).toString())
        assertEquals("2026-12-14T09:15Z", HfdlAdapter.positionTime(LocalTime.of(9, 15), rx).toString())  // clocks apart: 3.5 min ahead
        assertEquals("2026-12-13T10:20Z", HfdlAdapter.positionTime(LocalTime.of(10, 20), rx).toString())
    }

    @Test fun keysAndFields() {
        // FNV-1a of "7/8942/43", its low 24 bits
        var h = 0x811c9dc5L
        for (b in "7/8942/43".toByteArray()) {
            h = h xor (b.toLong() and 0xff)
            h = (h * 0x01000193L) and 0xffffffffL
        }
        assertEquals(String.format("%06x", h and 0xffffff), HfdlAdapter.linkId(7, 8942, 43))
        assertEquals("f0f0f1", HfdlAdapter.icao(JSONObject().put("icao", "F0F0F1")))
        assertNull(HfdlAdapter.icao(JSONObject().put("icao", "000000")))
        assertNull(HfdlAdapter.icao(JSONObject().put("icao", "F0F0F")))
        assertEquals("TST001", HfdlAdapter.flightId(" TST001 "))
        assertNull(HfdlAdapter.flightId("TST 01"))
        assertEquals("TEST01", HfdlAdapter.registration(".TEST01"))
        assertEquals("N0TEST", HfdlAdapter.registration(".N0TEST"))
        assertNull(HfdlAdapter.registration("HELLO WORLD"))
        assertEquals("_d", HfdlAdapter.acarsLabel("_\u007f"))
        assertEquals("H1", HfdlAdapter.acarsLabel("H1"))
        assertNull(HfdlAdapter.acarsLabel("H"))
    }

    @Test fun theSystemTable() {
        assertEquals(52, table.version)
        assertEquals("Al Muharraq, Bahrain", table.station(15)!!.name)
        assertEquals(listOf(21982, 17967, 13312, 10030, 8885, 6646, 5544, 2986), table.station(15)!!.freqsKhz)
        assertEquals(listOf(8843, 8885, 8939, 8942, 8948), table.channels(8_901_000, 250_000))
        // the whole table, as the APK carries it, once it was fetched (native/fetch-sources.sh)
        val full = File(System.getProperty("kr.nativedir") ?: "../native", "third_party/dumphfdl/etc/systable.conf")
        assumeTrue("dumphfdl's sources are not fetched", full.isFile)
        val t = HfdlSystemTable.read(full)
        assertEquals(52, t.version)
        assertEquals(16, t.stations.size)
        assertEquals(
            listOf(8825, 8834, 8843, 8885, 8886, 8894, 8912, 8921, 8927, 8936, 8939, 8942, 8948, 8957, 8977),
            t.channels(8_901_000, 250_000),
        )
        for (st in t.stations) {
            assertTrue(st.name, st.lat in -90.0..90.0 && st.lon in -180.0..180.0 && st.freqsKhz.isNotEmpty())
        }
    }

    @Test fun theCommand() {
        val cmd = HfdlProgram.command("/lib/libdumphfdl.so", 8_901_000, 250_000, "/files/hfdl/systable.conf", listOf(8885, 8942))
        assertEquals(
            listOf(
                "/lib/libdumphfdl.so", "--iq-file", "-", "--sample-format", "CU8", "--sample-rate", "250000", "--centerfreq", "8901.000",
                "--system-table", "/files/hfdl/systable.conf", "--output", "decoded:json:file:path=-", "8885", "8942",
            ),
            cmd,
        )
        // never the options that would print what the app does not send, or anything but decoded PDUs
        for (bad in listOf("--output-corrupted-pdus", "--output-mpdus", "--raw-frames", "--station-id", "--statsd")) assertFalse(bad in cmd)
        assertNotNull(cmd)
    }

    private fun script(body: String) = File.createTempFile("fake-dumphfdl", ".sh").apply {
        deleteOnExit()
        writeText("#!/bin/sh\n$body\n")
        setExecutable(true)
    }

    /**
     * A check is a refusal only on dumphfdl's own word (a status of 1 to 127, its reason the last
     * line); one ended by a signal (the low-memory killer's kill -9, a crash) or not answered in
     * time could not be made, which is no reason to stop the source.
     */
    @Test fun aCheckNotMadeIsNotARejection() {
        assumeTrue(File("/bin/sh").canExecute())
        assertEquals(
            HfdlProgram.Check("dumphfdl ended with status 137", rejected = false),
            HfdlProgram.check(listOf(script("kill -9 $$").path)),
        )
        assertEquals(
            HfdlProgram.Check("dumphfdl ended with status 139", rejected = false),
            HfdlProgram.check(listOf(script("kill -SEGV $$").path)),
        )
        assertEquals(
            HfdlProgram.Check("dumphfdl did not end on an empty input in 0 s", rejected = false),
            HfdlProgram.check(listOf(script("exec sleep 30").path), timeoutMs = 300),
        )
        assertEquals(
            HfdlProgram.Check("Could not read the system table (status 1)", rejected = true),
            HfdlProgram.check(listOf(script("echo 'Could not read the system table' >&2; exit 1").path)),
        )
        assertNull(HfdlProgram.check(listOf(script("exit 0").path)))
    }

    private fun JSONArray.toList(): List<Int> = (0 until length()).map { getInt(it) }
}
