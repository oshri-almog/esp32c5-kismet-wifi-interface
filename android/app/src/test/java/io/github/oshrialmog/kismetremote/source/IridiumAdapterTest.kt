package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File

/**
 * iridium-sniffer's --kr-json lines as the Iridium contract's records (IridiumAdapter). The lines
 * are the decoder's own: the PC build of the app's iridium-sniffer and patch, on a synthetic
 * recording of test identities (satellites 120-123 near 0N 0E, the registrations TEST01 and
 * TEST02, the flight TST001), never anything heard on the air. The recording's ring alerts page
 * the made-up TMSI 0x7E570001 and its ACARS carry the text "TEST TEXT NEVER SENT", the message
 * number M01A and the acknowledgement NAK: none of them may ever leave the adapter, whatever a
 * line holds.
 */
class IridiumAdapterTest {
    private var clock = 1_000_000L
    private fun adapter(intervalMs: Long = 60_000, satEveryMs: Long = 10_000) = IridiumAdapter(intervalMs, satEveryMs) { clock }

    private val start = """{"kr":"start","center_hz":1625500000,"rate":2400000,"threshold_db":16.0}"""
    private val ira = """{"kr":"ira","t_ms":1797239681161.062,"freq_hz":1626261836,"mag_db":24.85,"sat":120,"beam":7,"lat":0.39,"lon":-0.29,"alt_km":781}"""
    private val ira2 = """{"kr":"ira","t_ms":1797239680981.062,"freq_hz":1626268350,"mag_db":25.80,"sat":123,"beam":12,"lat":-0.71,"lon":-0.80,"alt_km":778}"""
    private val ibc = """{"kr":"ibc","t_ms":1797239680900.062,"freq_hz":1625353997,"mag_db":22.42,"sat":121,"beam":23}"""
    private val ul = """{"kr":"burst","t_ms":1797239680928.060,"freq_hz":1625939541,"dir":"ul","mag_db":19.45,"noise_db":-70.02,"conf":86,"sym":191}"""
    private val dl = """{"kr":"burst","t_ms":1797239680900.062,"freq_hz":1625353997,"dir":"dl","mag_db":22.42,"noise_db":-70.23,"conf":96,"sym":149}"""
    private val acarsUl = """{"kr":"acars","t_ms":1797239689184.061,"freq_hz":1625864999,"mag_db":20.65,"dir":"ul","mode":"2","reg":".TEST01","label":"H1","blk":"1","flight":"TST001","more":false}"""
    private val acarsDl = """{"kr":"acars","t_ms":1797239681884.062,"freq_hz":1625638999,"mag_db":22.91,"dir":"dl","mode":"2","reg":".TEST02","label":"SA","blk":"A","more":false}"""
    private val stats = """{"kr":"stats","detected":1204,"ok":1187,"dropped":0,"srr_pct":98.6}"""

    /** The same fields and values (org.json keeps no order) */
    private fun assertJson(expected: String, actual: JSONObject) =
        assertTrue("$actual, not $expected", JSONObject(expected).similar(actual))

    private fun records(out: List<SondeAdapter.Out>, type: String) =
        out.filterIsInstance<SondeAdapter.Record>().filter { it.jsonType == type }.map { JSONObject(it.json) }

    @Test fun anAircraftsAcarsBlock() {
        val a = adapter()
        val out = a.adapt(acarsUl) + a.adapt(acarsDl)
        val r = records(out, IridiumAdapter.SATCOM_TYPE)
        assertEquals(2, r.size)
        assertJson(
            """{"link":"iridium","registration":"TEST01","direction":"air_to_ground","flight":"TST001","label":"H1","mode":"2","block_id":"1","more":false,"freq_khz":1625865,"level_db":20.65}""",
            r[0],
        )
        // to the aircraft: no flight
        assertJson(
            """{"link":"iridium","registration":"TEST02","direction":"ground_to_air","label":"SA","mode":"2","block_id":"A","more":false,"freq_khz":1625639,"level_db":22.91}""",
            r[1],
        )
        assertEquals("last: ACARS TEST02 label SA", a.last)
        for (x in out.filterIsInstance<SondeAdapter.Record>()) assertNull(x.json, IridiumAdapter.problem(x.jsonType, x.json))
    }

    @Test fun satellitesFromRingAlertsAndBroadcasts() {
        val a = adapter()
        val out = a.adapt(start) + a.adapt(ira) + a.adapt(ibc)
        val r = records(out, IridiumAdapter.SAT_TYPE)
        assertJson(
            """{"sat_id":120,"beam_id":7,"source":"ira","freq_khz":1626262,"level_db":24.85,"lat":0.39,"lon":-0.29,"alt_km":781,"frames":1}""",
            r[0],
        )
        // a broadcast gives no position
        assertJson("""{"sat_id":121,"beam_id":23,"source":"ibc","freq_khz":1625354,"level_db":22.42,"frames":1}""", r[1])
        assertEquals("listening at 1625.500 MHz +-1.2 MHz", out.filterIsInstance<SondeAdapter.Status>().single().text)
    }

    @Test fun aSatelliteAtMostEveryTenSecondsWithItsFramesSince() {
        val a = adapter()
        assertEquals(1, records(a.adapt(ira), IridiumAdapter.SAT_TYPE).size)
        repeat(5) {
            clock += 1000
            assertEquals(0, records(a.adapt(ira), IridiumAdapter.SAT_TYPE).size)
        }
        clock += 5000
        val r = records(a.adapt(ira), IridiumAdapter.SAT_TYPE).single()
        assertEquals(6, r.getInt("frames"))
        // another satellite is its own
        assertEquals(1, records(a.adapt(ira2), IridiumAdapter.SAT_TYPE).size)
        // the rest at the end
        clock += 1000
        a.adapt(ira)
        val left = records(a.flush(), IridiumAdapter.SAT_TYPE)
        assertEquals(1, left.size)
        assertEquals(1, left[0].getInt("frames"))
    }

    @Test fun theActivityOfAMinute() {
        val a = adapter()
        a.adapt(start)
        repeat(3) { a.adapt(ul) }
        a.adapt(dl.replace("22.42", "30.5"))
        a.adapt(dl)
        a.adapt(ira)
        a.adapt(ibc)
        a.adapt(acarsUl)
        a.adapt(stats)
        clock += 60_000
        val act = records(a.adapt(dl), IridiumAdapter.ACTIVITY_TYPE).single()
        assertJson(
            """{"interval_s":60,"center_khz":1625500,"span_khz":2400,"bursts_dl":3,"bursts_ul":3,"bursts_other":0,""" +
                """"ul_level_db_max":19.45,"ul_level_db_mean":19.45,"dl_level_db_max":30.5,"ira":1,"ibc":1,"acars":1,"satellites":2}""",
            act,
        )
        // the next interval starts empty
        clock += 60_000
        val next = records(a.adapt(start), IridiumAdapter.ACTIVITY_TYPE).single()
        assertEquals(0, next.getInt("bursts_dl"))
        assertFalse(next.has("dl_level_db_max"))
    }

    /** What the decoder's lines could hold, or a changed decoder could print: none of it ever leaves */
    @Test fun nothingButTheContractsFieldsEverLeaves() {
        val a = adapter()
        val secrets = listOf("7E570001", "7e570001", "2119630849", "TEST TEXT NEVER SENT", "M01A", "NAK", "SECRET", "+1555")
        val hostile = listOf(
            // the fields of an ACARS line with what it must not carry
            acarsUl.replace("\"more\":false", "\"more\":false,\"text\":\"TEST TEXT NEVER SENT\",\"msgno\":\"M01A\",\"ack\":\"NAK\""),
            // a ring alert with its pages
            ira.replace("\"alt_km\":781", "\"alt_km\":781,\"pages\":[{\"tmsi\":\"7E570001\",\"msc_id\":1}],\"tmsi\":2119630849"),
            // kinds the app does not keep: voice, pager messages, SBD, a raw frame, a handset position
            """{"kr":"voc","t_ms":1,"freq_hz":1626000000,"data":"SECRET"}""",
            """{"kr":"msg","t_ms":1,"freq_hz":1626000000,"ric":1234,"text":"SECRET"}""",
            """{"kr":"ims","text":"SECRET"}""",
            """{"kr":"sbd","payload":"SECRET"}""",
            """{"kr":"position","lat":10.5,"lon":10.5,"tmsi":"7E570001"}""",
            "RAW: i-1797239687-t1 0000135.9842 1625354000 N:43.27-99.81 I:00000000000 100% 0.77086 131 001100 SECRET",
            "IRA: p-1797239687-e000 000000216.98 1626268333 100% -30.62|-074.79|30.70 112 DL sat:120 beam:07 pos=(+00.39/-000.29) alt=781 RAI:48 ?00 bc_sb:07 PAGE(tmsi:7e570001 msc_id:01)",
            "ACARS: 2026-12-14T09:14:47Z UL Mode:2 REG:TEST01 ACK:NAK Label:H1 bID:1 [TEST TEXT NEVER SENT]",
            // a registration that is text, not an identifier (the block refused), and a flight (the
            // block sent without it)
            acarsUl.replace(".TEST01", "SECRET MESSAGE"),
            acarsUl.replace("TST001", "+1555 SECRET"),
            // fields outside their ranges
            ira.replace("\"sat\":120", "\"sat\":300"),
            ira.replace("\"beam\":7", "\"beam\":0"),
            ibc.replace("1625353997", "1700000000"),  // outside the band: dropped, not refused
            ul.replace("19.45", "1e999"),
            acarsDl.replace("\"more\":false", "\"more\":false,\"flight\":\"TST002\""),
            "not json",
            "{\"kr\":",
            "",
        )
        val out = hostile.flatMap { a.adapt(it) } + a.flush()
        for (o in out) {
            val text = when (o) {
                is SondeAdapter.Record -> o.json
                is SondeAdapter.Status -> o.text
                is SondeAdapter.Log -> o.text
                is SondeAdapter.Problem -> o.text
                is SondeAdapter.Tune -> ""
            }
            for (s in secrets) assertFalse("$s in $o", text.contains(s))
            if (o is SondeAdapter.Record) {
                assertNull(o.json, IridiumAdapter.problem(o.jsonType, o.json))
                assertTrue(o.jsonType in IridiumAdapter.TYPES)
            }
        }
        // the ACARS lines' identifiers and the ring alert's satellite still go, without what was added
        val sent = out.filterIsInstance<SondeAdapter.Record>()
        assertEquals(2, sent.count { it.jsonType == IridiumAdapter.SATCOM_TYPE })
        // the flight that is a flight number kept, the one that is text left out
        assertEquals(listOf("TST001"), sent.mapNotNull { JSONObject(it.json).optString("flight").ifEmpty { null } })
        assertEquals(1, sent.count { it.jsonType == IridiumAdapter.SAT_TYPE })
        // five lines of kinds it does not keep and five that are not its JSON dropped; five
        // refused; one outside the band
        assertEquals(10L, a.ignored)
        assertEquals(5L, a.refused)
        assertEquals(1L, a.outOfBand)
    }

    /** An aircraft's flight field blank (spaces) or no flight number: the block goes without it, no warning */
    @Test fun aBlankOrOddFlightIsLeftOut() {
        val a = adapter()
        val out = listOf("      ", "", "tst001", "TST-01", "\\u0001TST0").flatMap { a.adapt(acarsUl.replace("TST001", it)) }
        val r = records(out, IridiumAdapter.SATCOM_TYPE)
        assertEquals(5, r.size)
        for (x in r) {
            assertFalse(x.toString(), x.has("flight"))
            assertEquals("TEST01", x.getString("registration"))
        }
        assertEquals(0L, a.refused)
        assertTrue(out.none { it is SondeAdapter.Problem })
        assertEquals("last: ACARS TEST01 label H1", a.last)
        // padded with spaces, it is the flight
        assertEquals("TST1", records(a.adapt(acarsUl.replace("TST001", "TST1  ")), IridiumAdapter.SATCOM_TYPE).single().getString("flight"))
    }

    /**
     * Frames outside the band (a centre at the band's edge, as low as 1615 MHz, hears 1613.8 MHz and
     * up): dropped and counted, a log line once a minute, never a warning or a Kismet message
     */
    @Test fun framesOutsideTheBandAreDroppedQuietly() {
        val a = adapter()
        val out = a.adapt(ul.replace("1625939541", "1614100000")) +
            a.adapt(dl.replace("1625353997", "1615000000")) +
            a.adapt(ibc.replace("1625353997", "1614500000")) +
            a.adapt(acarsUl.replace("1625864999", "1626800000"))
        assertTrue(out.none { it is SondeAdapter.Record || it is SondeAdapter.Problem })
        assertEquals(1, out.filterIsInstance<SondeAdapter.Log>().size)
        assertEquals("iridium-sniffer: a burst at 1614.100 MHz, outside the Iridium band, dropped (1 so far)", (out.first() as SondeAdapter.Log).text)
        assertEquals(4L, a.outOfBand)
        assertEquals(0L, a.refused)
        // not in the activity either
        val act = records(a.flush(), IridiumAdapter.ACTIVITY_TYPE)
        assertTrue(act.isEmpty())
        // a frequency that is not a number is still the decoder's fault
        a.adapt(ul.replace("1625939541", "\"x\""))
        assertEquals(1L, a.refused)
    }

    @Test fun theContractsChecks() {
        val ok = """{"link":"iridium","registration":"TEST01","direction":"air_to_ground","flight":"TST001","label":"H1","mode":"2","more":false,"freq_khz":1625865,"level_db":20.65}"""
        assertNull(IridiumAdapter.problem("satcom", ok))
        assertEquals("a field outside the contract: text", IridiumAdapter.problem("satcom", ok.replace("}", ",\"text\":\"x\"}")))
        assertEquals("a flight in a block to the aircraft", IridiumAdapter.problem("satcom", ok.replace("air_to_ground", "ground_to_air")))
        assertEquals("it lacks registration", IridiumAdapter.problem("satcom", ok.replace("\"registration\":\"TEST01\",", "")))
        assertTrue(IridiumAdapter.problem("satcom", ok.replace("1625865", "1090000"))!!.startsWith("freq_khz"))
        val sat = """{"sat_id":120,"beam_id":7,"source":"ibc","frames":1,"freq_khz":1625354,"level_db":22.4,"lat":0.4,"lon":-0.3,"alt_km":780}"""
        assertEquals("a position from a broadcast (only ring alerts give one)", IridiumAdapter.problem("iridium_sat", sat))
        assertEquals("lat, lon and alt_km go together", IridiumAdapter.problem("iridium_sat", sat.replace(",\"alt_km\":780", "")))
        assertEquals("not a record type of the contract: RTL433", IridiumAdapter.problem("RTL433", "{}"))
        // a registration's padding dots off; text that is no registration refused
        assertEquals("N12345", IridiumAdapter.registration(".N12345"))
        assertEquals("G-ABCD", IridiumAdapter.registration(".G-ABCD"))
        assertNull(IridiumAdapter.registration("......."))
        assertNull(IridiumAdapter.registration("A B C"))
        assertNull(IridiumAdapter.registration("abc"))
    }

    /** The repository's fixtures (tests/sdr), which tools/sdr_replay.py replays into Kismet: {"type", "tag", "json"} lines */
    private fun fixture(name: String): List<Pair<String?, JSONObject>>? {
        val f = File(File(System.getProperty("kr.appdir") ?: "."), "../../tests/sdr/$name")
        if (!f.isFile) return null
        var expect: String? = null
        val out = mutableListOf<Pair<String?, JSONObject>>()
        for (line in f.readLines()) {
            Regex("^# expect (\\w+)").find(line)?.let { expect = it.groupValues[1] }
            if (line.isBlank() || line.startsWith("#")) continue
            out += expect to JSONObject(line)
            expect = null
        }
        return out
    }

    @Test fun theExamplesHoldToTheContract() {
        val ex = fixture("iridium.jsonl")
        assumeTrue("no tests/sdr/iridium.jsonl", ex != null)
        assertTrue(ex!!.size >= 10)
        for ((_, r) in ex) assertNull(r.toString(), IridiumAdapter.problem(r.getString("type"), r.get("json").toString()))
        assertEquals(IridiumAdapter.TYPES, ex.map { it.second.getString("type") }.toSet())
    }

    @Test fun theHostileRecordsAreRefused() {
        val hostile = fixture("iridium_hostile.jsonl")
        assumeTrue("no tests/sdr/iridium_hostile.jsonl", hostile != null)
        assertTrue(hostile!!.size >= 10)
        for ((expect, r) in hostile) {
            val why = IridiumAdapter.problem(r.getString("type"), r.get("json").toString())
            assertTrue("${r.getString("tag")} passed", why != null)
            if (expect == "ignore") assertTrue(why, why!!.startsWith("not a record type of the contract"))
        }
    }

    @Test fun theRecordTypesAndFieldsAreTheContracts() {
        assertEquals(setOf("satcom", "iridium_sat", "iridium_activity"), IridiumAdapter.TYPES)
        assertEquals(
            setOf("link", "registration", "direction", "flight", "label", "mode", "block_id", "more", "freq_khz", "level_db"),
            IridiumAdapter.fields("satcom"),
        )
        assertEquals(setOf("sat_id", "beam_id", "source", "frames", "freq_khz", "level_db", "lat", "lon", "alt_km"), IridiumAdapter.fields("iridium_sat"))
    }
}
