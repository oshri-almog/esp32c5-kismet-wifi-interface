package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.kismet.KismetV3
import io.github.oshrialmog.kismetremote.rtl.RtlMode
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The FLARM-band records: flarm-contract-examples.jsonl holds lines the app's decoder
 * (native/flarm.c) printed, from packet fixtures and from test recordings (test identities near
 * 0N 0E), every one of which the contract allows; flarm-contract-hostile.jsonl holds lines each
 * of which breaks one of its rules (contract-hostile.md lists them), every one of which it refuses.
 */
class FlarmAdapterTest {
    private fun lines(name: String): List<String> =
        javaClass.getResourceAsStream("/$name")!!.bufferedReader().readLines().filter { it.isNotBlank() }

    private val examples = lines("flarm-contract-examples.jsonl")
    private val hostile = lines("flarm-contract-hostile.jsonl")

    private fun first(protocol: String, also: String = "") = examples.first { it.contains("\"protocol\":\"$protocol\"") && it.contains(also) }

    @Test fun theDecodersRecordsPassAsTheyAre() {
        assertTrue(examples.size >= 10)
        for (l in examples) {
            assertNull(l, FlarmAdapter.problem(l))
            assertSame(l, FlarmAdapter.record(l))
        }
        assertEquals(setOf("adsl", "ogn", "flarm"), examples.map { FlarmAdapter.jsonType(it) }.toSet())
    }

    @Test fun everyHostileLineIsRefused() {
        assertTrue(hostile.size >= 10)
        for (l in hostile) {
            assertNotNull(l, FlarmAdapter.problem(l))
            assertNull(FlarmAdapter.record(l))
        }
    }

    @Test fun strictJsonByItsOwnReading() {
        // Android's org.json keeps the last of a name given twice and takes unquoted names and
        // '='; the JVM's (these tests') throws on some: FlarmAdapter reads the line itself first
        val dup = hostile.first { it.contains("\"address\":\"zzzzzz\"") }
        assertEquals("a field twice: address", FlarmAdapter.flatProblem(dup))
        assertEquals("a field twice: address", FlarmAdapter.problem(dup))
        val adsl = first("adsl")
        for ((line, why) in listOf(
            adsl.replace("\"amt\":", "amt:") to "not strict JSON: a name that is not a string",
            adsl.replace("\"amt\":", "\"amt\"=") to "not strict JSON: no ':' after amt",
            adsl.replace("\"amt\":", "\"amt\"=>") to "not strict JSON: no ':' after amt",
            "$adsl {}" to "not strict JSON: something after the object",
            adsl.replace("\"sil\":0", "\"sil\":{}") to "not strict JSON: sil is no string, number or flag",
            adsl.replace("\"sil\":0", "\"sil\":01") to "not strict JSON: after sil",
            adsl.replace("\"sil\":0", "\"sil\":'0'") to "not strict JSON: sil is no string, number or flag",
            "[1]" to "not a JSON object",
        )) {
            assertEquals(line, why, FlarmAdapter.flatProblem(line))
            assertNotNull(FlarmAdapter.problem(line))
        }
        // strict JSON it reads as it is: escapes, white space, an empty object
        assertNull(FlarmAdapter.flatProblem(" {\"a\\u0041\":\"x\\\"\\n\", \"b\" : -1.5e3 , \"c\":true,\"d\":null} "))
        assertNull(FlarmAdapter.flatProblem("{}"))
        assertEquals("a field twice: aA", FlarmAdapter.flatProblem("{\"aA\":1,\"a\\u0041\":2}"))
        for (l in examples) assertNull(l, FlarmAdapter.flatProblem(l))
    }

    @Test fun ognTopCodesAreInTheContract() {
        // every variable-resolution field at its top code, as the decoder printed it
        val top = first("ogn", "\"gs_ms\":383.6")
        for (f in listOf("\"dop\":24.6", "\"alt_msl_m\":61436", "\"alt_std_m\":61691", "\"climb_ms\":-95.6", "\"turn_dps\":47.6")) {
            assertTrue(f, top.contains(f))
        }
        assertSame(top, FlarmAdapter.record(top))
        assertNull(FlarmAdapter.record(top.replace("\"dop\":24.6", "\"dop\":24.7")))
        assertNull(FlarmAdapter.record(top.replace("\"alt_std_m\":61691", "\"alt_std_m\":61692")))
    }

    @Test fun eachGoesToKismetAsItsProtocol() {
        for (p in listOf("adsl", "ogn", "flarm")) {
            val r = FlarmAdapter.record(first(p))!!
            assertEquals(p, RtlSource.jsonType(RtlMode.FLARM, r))
            val fr = KismetV3.decode(KismetV3.jsonreport(5, RtlSource.jsonType(RtlMode.FLARM, r), 1790000000, 0, r))
            val j = fr[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
            assertEquals(p, j[1L])
            assertEquals(p, JSONObject(j[4L] as String).getString("protocol"))
        }
        // the other modes keep their one type
        assertEquals("uat978", RtlSource.jsonType(RtlMode.UAT978, first("adsl")))
    }

    @Test fun privacyRules() {
        val flarm = first("flarm")
        // FLARM: an identity, never a position, nothing of its encrypted payload, no NoTrack
        assertNull(FlarmAdapter.record(flarm.replace("\"stealth\":false", "\"stealth\":false,\"lat\":0.05,\"lon\":0.07")))
        assertNull(FlarmAdapter.record(flarm.replace("\"stealth\":false", "\"stealth\":false,\"payload\":\"00ff\"")))
        assertNull(FlarmAdapter.record(flarm.replace("\"stealth\":false", "\"stealth\":false,\"no_track\":true")))
        assertFalse("lat" in FlarmAdapter.fields("flarm"))
        // OGN in stealth: its identity, no position
        val ogn = first("ogn", "\"lat\"")
        assertNull(FlarmAdapter.record(ogn.replace("\"stealth\":false", "\"stealth\":true")))
        assertNotNull(FlarmAdapter.record(first("ogn", "\"stealth\":true")))
        // free text of any name
        assertNull(FlarmAdapter.record(first("adsl").replace("\"nac_v\":2,", "\"nac_v\":2,\"text\":\"hello\",")))
    }

    @Test fun summaries() {
        assertEquals("last: ADS-L f00001 (ICAO)", FlarmAdapter.summary(first("adsl", "f00001")))
        assertEquals("last: FLARM ee0003 (FLARM ID, stealth)", FlarmAdapter.summary(first("flarm", "ee0003")))
        assertEquals("last: OGN 0e0003 (OGN ID, stealth, no position)", FlarmAdapter.summary(first("ogn", "\"stealth\":true")))
        assertNull(FlarmAdapter.summary("{ not json"))
        assertEquals("random", FlarmAdapter.amtType(0))
        assertEquals("reserved", FlarmAdapter.amtType(4))
        assertEquals("manufacturer", FlarmAdapter.amtType(63))
    }

    @Test fun theCardCountsWhatWasKeptBack() {
        // FlarmReceiver.stats: 6 withheld, 7 OGN unverified, 8 CRC failures
        assertNull(RtlSource.flarmKeptBack(LongArray(9)))
        assertNull(RtlSource.flarmKeptBack(LongArray(6)))
        assertEquals(
            "kept back: 90 withheld (NoTrack, encrypted, other kinds), 150 OGN unverified (not sent), 3 failed CRC",
            RtlSource.flarmKeptBack(longArrayOf(0, 0, 0, 0, 0, 0, 90, 150, 3)),
        )
        assertEquals("kept back: 2 failed CRC", RtlSource.flarmKeptBack(longArrayOf(0, 0, 0, 0, 0, 0, 0, 0, 2)))
    }

    @Test fun thePollerSendsOnlyTheContract() {
        val good = first("adsl")
        val bad = hostile.first()
        val refused = mutableListOf<String>()
        val sent = RtlSource.sendable(RtlMode.FLARM, listOf(good, bad)) { f, _ -> refused += f }
        assertEquals(listOf(good), sent)
        assertEquals(listOf(bad), refused)
        assertEquals(FlarmAdapter.summary(good), RtlSource.lastSummary(RtlMode.FLARM, sent))
        val card = RtlSource.SondeCard()
        val r = RtlSource.Refusals(card, "FLARM-band", "the FLARM-band contract")
        assertEquals("1 FLARM-band record not sent (outside the FLARM-band contract): x", r.refuse("x", 1000))
    }
}
