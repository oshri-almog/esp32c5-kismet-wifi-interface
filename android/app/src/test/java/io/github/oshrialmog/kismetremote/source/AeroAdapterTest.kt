package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * kr-aero's lines into the satcom contract's records (AeroAdapter). The lines are kr-aero's own,
 * as it printed them decoding a synthetic recording made for its tests (test identities only:
 * AES IDs F00001-F00005, in ICAO's temporary-allocation block, registrations TEST01-TEST04),
 * and the same lines changed as a broken or hostile kr-aero might print them.
 */
class AeroAdapterTest {
    private val acars1200 =
        """{"kr":"msg","kind":"acars","freq_hz":1545124261,"bps":1200,"aes":"f00001","ges":126,"reg":"TEST01","label":"H1","bi":"A","mode":"2","text":true,"snr_db":19.9,"ebno_db":18.8}"""
    private val noText600 =
        """{"kr":"msg","kind":"acars","freq_hz":1545119063,"bps":600,"aes":"f00002","ges":126,"reg":"TEST02","label":"_d","bi":"B","mode":"2","text":false,"snr_db":19.9,"ebno_db":19.4}"""
    private val data600 = """{"kr":"msg","kind":"data","freq_hz":1545214573,"bps":600,"aes":"f00005","ges":126,"snr_db":19.8,"ebno_db":18.9}"""
    private val weak600 =
        """{"kr":"msg","kind":"acars","freq_hz":1545119063,"bps":600,"aes":"f00002","ges":126,"reg":"TEST02","label":"_d","bi":"B","mode":"2","text":false,"snr_db":3.7,"ebno_db":4.2}"""

    private fun one(line: String): AeroAdapter.Out = AeroAdapter().adapt(line).single()

    private fun record(line: String): JSONObject = JSONObject((one(line) as AeroAdapter.Record).json)

    @Test fun anAcarsUplinkIsItsIdentifiersOnly() {
        val r = record(acars1200)
        val want = JSONObject(
            """{"link":"aero","kind":"acars","direction":"ground_to_air","address":"f00001","icao":true,"ges":126,"registration":"TEST01",""" +
                """"label":"H1","block_id":"A","mode":"2","has_text":true,"freq_khz":1545124,"bps":1200,"snr_db":19.9,"ebno_db":18.8}""",
        )
        assertTrue(r.toString(), want.similar(r))
        assertNull(AeroAdapter.problem(r.toString()))
        assertEquals("satcom", AeroAdapter.JSON_TYPE)
    }

    @Test fun everyRealLineMakesARecordOfTheContract() {
        for (line in listOf(acars1200, noText600, data600, weak600)) {
            val r = record(line)
            assertNull(line, AeroAdapter.problem(r.toString()))
            assertTrue(r.keySet().all { it in AeroAdapter.FIELDS })
            assertTrue(AeroAdapter.REQUIRED.all { r.has(it) })
        }
        // a label's DEL, as kr-aero shows it ("_d"), and an ACARS message without text
        assertEquals("_d", record(noText600).getString("label"))
        assertFalse(record(noText600).getBoolean("has_text"))
        // a data message (not ACARS): none of ACARS's fields
        val d = record(data600)
        assertEquals("data", d.getString("kind"))
        assertTrue(AeroAdapter.ACARS_ONLY.none { d.has(it) })
    }

    @Test fun theCardSaysWhatWasHeardLast() {
        val a = AeroAdapter()
        a.adapt(acars1200)
        assertEquals("last: Aero f00001 TEST01 H1 on 1545.124 MHz", a.last)
        a.adapt(data600)
        assertEquals("last: Aero f00005 on 1545.215 MHz", a.last)
    }

    /** Whatever else a line holds, above all text, never reaches Kismet */
    @Test fun nothingButTheContractsFieldsGoesOn() {
        val o = JSONObject(acars1200).put("msg_text", "TST001 HELLO").put("text_body", "x").put("lat", 0.5).put("lon", 0.5)
            .put("nested", JSONObject().put("a", 1))
        val r = record(o.toString())
        assertEquals(record(acars1200).toMap(), r.toMap())
        assertFalse(r.toString().contains("HELLO"))
    }

    @Test fun aLineOutsideTheContractIsNotSent() {
        fun refused(change: (JSONObject) -> Unit): String {
            val o = JSONObject(acars1200).also(change)
            val out = one(o.toString())
            assertTrue("sent: $o", out is AeroAdapter.Problem)
            return (out as AeroAdapter.Problem).text
        }
        // text where its flag is: never sent, the message is not
        assertTrue(refused { it.put("text", "TST001 HELLO") }.contains("without its text flag"))
        assertTrue(refused { it.put("aes", "F00001") }.contains("AES ID"))
        assertTrue(refused { it.put("aes", "000000") }.contains("AES ID"))
        assertTrue(refused { it.put("aes", "f000011") }.contains("AES ID"))
        assertTrue(refused { it.put("aes", 15728641) }.contains("no AES ID"))
        assertTrue(refused { it.remove("ges") }.contains("ground earth station"))
        assertTrue(refused { it.put("ges", 300) }.contains("ground earth station"))
        assertTrue(refused { it.put("freq_hz", 1_546_137_300.5) }.contains("no frequency"))
        assertTrue(refused { it.put("freq_hz", 1_090_000_000) }.contains("outside 1525-1559 MHz"))
        assertTrue(refused { it.put("bps", 8400) }.contains("bit rate"))
        assertTrue(refused { it.put("bps", "600") }.contains("no bit rate"))
        assertTrue(refused { it.put("kind", "cassign") }.contains("kind"))
        assertTrue(refused { it.remove("kind") }.contains("kind"))
    }

    @Test fun aFieldThatDoesNotHoldIsLeftOut() {
        fun r(change: (JSONObject) -> Unit) = record(JSONObject(acars1200).also(change).toString())
        assertFalse(r { it.put("reg", "test01") }.has("registration"))
        assertFalse(r { it.put("reg", "TEST 01") }.has("registration"))
        assertFalse(r { it.put("reg", "TEST0123") }.has("registration"))
        assertFalse(r { it.put("reg", "HELLO\"},{\"a") }.has("registration"))
        assertFalse(r { it.put("label", "H1X") }.has("label"))
        assertFalse(r { it.put("label", "H ") }.has("label"))
        assertFalse(r { it.put("bi", "\\") }.has("block_id"))
        assertFalse(r { it.put("mode", 2) }.has("mode"))
        assertFalse(r { it.put("snr_db", 1e9) }.has("snr_db"))
        assertFalse(r { it.put("snr_db", "20") }.has("snr_db"))
        assertFalse(r { it.put("ebno_db", -60) }.has("ebno_db"))
        assertEquals(12.3, r { it.put("ebno_db", 12.34) }.getDouble("ebno_db"), 0.0)
        // a data message's ACARS fields are not taken
        val d = record(JSONObject(data600).put("reg", "TEST05").put("label", "H1").put("text", true).toString())
        assertTrue(AeroAdapter.ACARS_ONLY.none { d.has(it) })
    }

    @Test fun kraerosOtherLinesAreForTheCardAndTheLog() {
        val a = AeroAdapter()
        val start = a.adapt("""{"kr":"start","center_hz":1545600000,"rate":1536000,"channels":18,"search_hz":3000}""")
        assertEquals(AeroAdapter.Status("listening on 18 channels, looking for the dongle's frequency error"), start[1])
        val off = a.adapt("""{"kr":"offset","offset_hz":1781,"lit":5}""")
        assertEquals(AeroAdapter.Status("the dongle is +1781 Hz off (5 channels heard)"), off[1])
        assertEquals(1781L, a.offsetHz)
        val stats = a.adapt("""{"kr":"stats","seconds":30,"locked":7,"lit":5,"channels":18,"messages":56,"calls":11,"restarts":0}""")
        assertEquals(AeroAdapter.Status("5 of 18 channels heard, 7 locked, 56 messages"), stats[1])
        assertTrue((stats[0] as AeroAdapter.Log).text.contains("11 C-channel assignments (not sent)"))
        val err = a.adapt("""{"kr":"error","message":"--channels: 8400 bps channels are C-channel voice, which kr-aero never decodes"}""")
        assertTrue(err[0] is AeroAdapter.Problem)
        assertEquals(AeroAdapter.Log("kr-aero: started at 1545.600 MHz, 1536000 samples/s; listening on 18 channels, looking for the dongle's frequency error"), start[0])
        // a line's content is never logged: only its length
        assertEquals(AeroAdapter.Log("kr-aero: a line that is not JSON (19 characters), not sent"), a.adapt("kr-aero: some words").single())
        assertEquals(AeroAdapter.Log("kr-aero: a line that is not JSON (9 characters), not sent"), a.adapt("{not json").single())
        assertEquals(AeroAdapter.Log("kr-aero: a line of a kind the app does not know (40 characters), not sent"), a.adapt("""{"kr":"text","text":"some message text"}""").single())
        assertTrue(a.adapt("").isEmpty())
        // none of them is a record
        assertTrue((start + off + stats + err).none { it is AeroAdapter.Record })
    }

    /** The contract's check refuses a record that does not hold to it, whoever made it */
    @Test fun theContractCheckRefusesWhatItDoesNotAllow() {
        val good = record(acars1200)
        assertNull(AeroAdapter.problem(good.toString()))
        fun bad(change: (JSONObject) -> Unit): String? = AeroAdapter.problem(JSONObject(good.toString()).also(change).toString())
        assertEquals("a field outside the contract: text", bad { it.put("text", "HELLO") })
        assertEquals("a field outside the contract: lat", bad { it.put("lat", 0.5) })
        // the satcom contract's reserved datalink positions: never in an aero record (contract version 1)
        assertTrue(bad { it.put("report_lat", 0.5).put("report_lon", 0.5).put("report_time_s", 1700000000).put("report_source", "adsc") }!!
            .startsWith("a field outside the contract: report_"))
        assertEquals("link is iridium", bad { it.put("link", "iridium") })
        assertEquals("direction is air_to_ground", bad { it.put("direction", "air_to_ground") })
        assertEquals("direction is uplink", bad { it.put("direction", "uplink") })
        assertEquals("it lacks freq_khz", bad { it.remove("freq_khz") })
        assertEquals("a field outside the contract: freq_hz", bad { it.put("freq_hz", 1545124261) })
        assertEquals("the frequency 1626000000 Hz is outside 1525-1559 MHz", bad { it.put("freq_khz", 1626000) })
        assertEquals("it has no frequency", bad { it.put("freq_khz", 1545124.5) })
        assertEquals("icao is false", bad { it.put("icao", false) })
        assertEquals("it lacks address", bad { it.remove("address") })
        assertEquals("an acars record without has_text", bad { it.remove("has_text") })
        assertEquals("registration is test01, which the contract does not allow", bad { it.put("registration", "test01") })
        assertEquals("snr_db is 19.94, which the contract does not allow", bad { it.put("snr_db", 19.94) })
        assertEquals("has_text in a data record", AeroAdapter.problem(JSONObject(record(data600).toString()).put("has_text", false).toString()))
        assertEquals("not a JSON object", AeroAdapter.problem("[1]"))
    }

    /** The contract's examples (tests/sdr/aero.jsonl, real kr-aero output through the adapter) hold to it */
    @Test fun theExamplesHoldToTheContract() {
        val ex = fixture("aero.jsonl")
        assumeTrue("no tests/sdr/aero.jsonl", ex != null)
        assertTrue(ex!!.size >= 10)
        for ((_, r) in ex) {
            assertEquals(AeroAdapter.JSON_TYPE, r.getString("type"))
            assertNull(r.toString(), AeroAdapter.problem(r.get("json").toString()))
        }
        // both kinds and the three bit rates
        assertEquals(setOf("acars", "data"), ex.map { it.second.getJSONObject("json").getString("kind") }.toSet())
        assertEquals(AeroAdapter.RATES, ex.map { it.second.getJSONObject("json").getInt("bps") }.toSet())
    }

    /** Every hostile record of tests/sdr/aero_hostile.jsonl is refused, as its "# expect" line says */
    @Test fun theHostileRecordsAreRefused() {
        val hostile = fixture("aero_hostile.jsonl")
        assumeTrue("no tests/sdr/aero_hostile.jsonl", hostile != null)
        assertTrue(hostile!!.size >= 10)
        for ((expect, r) in hostile) {
            val tag = r.getString("tag")
            if (expect == "ignore") {
                assertTrue(tag, r.getString("type") != AeroAdapter.JSON_TYPE)
                continue
            }
            assertEquals(tag, "reject", expect)
            assertEquals(tag, AeroAdapter.JSON_TYPE, r.getString("type"))
            assertTrue("$tag passed", AeroAdapter.problem(r.get("json").toString()) != null)
        }
    }

    /** A fixture of tests/sdr: its records, each with the status of the "# expect" line before it */
    private fun fixture(name: String): List<Pair<String?, JSONObject>>? {
        val f = File(File(System.getProperty("kr.appdir") ?: "."), "../../tests/sdr/$name")
        if (!f.isFile) return null
        var expect: String? = null
        val out = mutableListOf<Pair<String?, JSONObject>>()
        for (line in f.readLines()) {
            Regex("^# expect (\\w+)").find(line)?.let { expect = it.groupValues[1] }
            if (line.isBlank() || line.startsWith("#")) continue
            out += expect to JSONObject(line)
        }
        return out
    }

    private fun JSONObject.toMap(): Map<String, Any> = keySet().associateWith { get(it) }
}
