package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.kismet.KismetV3
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class Vdl2AdapterTest {

    /**
     * One burst's four frames as the app's dumpvdl2 (v2.7.0, built from the pinned sources) printed
     * them for a test signal: TEST identities (ICAO address f00001, .TEST01, TST001, ground station
     * 1f0001), positions near 0N 0E. An XID with the aircraft's location, an ACARS message with
     * text, an ACARS message with an ADS-C basic report, and the ground station's acknowledgement.
     */
    private val xid = """{"vdl2":{"app":{"name":"dumpvdl2","ver":"2.7.0"},"t":{"sec":1797242424,"usec":857267},"freq":136725000,"burst_len_octets":215,"hdr_bits_fixed":0,"octets_corrected_by_fec":0,"idx":0,"sig_level":-5.893446,"noise_level":-3.840913,"freq_skew":0.197118,"avlc":{"src":{"addr":"F00001","type":"Aircraft","status":"Airborne"},"dst":{"addr":"1F0001","type":"Ground station"},"cr":"Command","frame_type":"U","cmd":"XID","pf":true,"xid":{"err":false,"type":"XID_CMD_LE","type_descr":"Link Establishment","vdl_params":[{"name":"conn_mgmt","value":0},{"name":"ac_location","value":{"loc":{"lat":0.100000,"lon":0.200000},"alt":10000}}]}}}}"""
    private val text = """{"vdl2":{"app":{"name":"dumpvdl2","ver":"2.7.0"},"t":{"sec":1797242424,"usec":857267},"freq":136725000,"burst_len_octets":215,"hdr_bits_fixed":0,"octets_corrected_by_fec":0,"idx":1,"sig_level":-5.893446,"noise_level":-3.840913,"freq_skew":0.197118,"avlc":{"src":{"addr":"F00001","type":"Aircraft","status":"Airborne"},"dst":{"addr":"1F0001","type":"Ground station"},"cr":"Command","frame_type":"I","rseq":0,"sseq":0,"poll":false,"acars":{"err":false,"crc_ok":true,"more":false,"reassembly":"skipped","reg":".TEST01","mode":"2","label":"H1","blk_id":"1","ack":"!","flight":"TST001","msg_num":"M00","msg_num_seq":"A","msg_text":"TEST MESSAGE 0 NOT REAL"}}}}"""
    private val adsc = """{"vdl2":{"app":{"name":"dumpvdl2","ver":"2.7.0"},"t":{"sec":1797242424,"usec":857267},"freq":136725000,"burst_len_octets":215,"hdr_bits_fixed":0,"octets_corrected_by_fec":0,"idx":2,"sig_level":-5.893446,"noise_level":-3.840913,"freq_skew":0.197118,"avlc":{"src":{"addr":"F00001","type":"Aircraft","status":"Airborne"},"dst":{"addr":"1F0001","type":"Ground station"},"cr":"Command","frame_type":"I","rseq":1,"sseq":0,"poll":false,"acars":{"err":false,"crc_ok":true,"more":false,"reassembly":"out of sequence","reg":".TEST01","mode":"2","label":"B6","blk_id":"1","ack":"!","flight":"TST001","msg_num":"M00","msg_num_seq":"B","msg_text":"/TESTGSA.ADS.TEST01070016780155888B8000062094","arinc622":{"msg_type":"adsc_msg","crc_ok":true,"gs_addr":"TESTGSA","air_addr":".TEST01","adsc":{"tags":[{"basic_report":{"lat":0.123425,"lon":0.234489,"alt":35000,"ts_sec":0.000000,"pos_accuracy_nm":8.000000,"nav_redundancy":false,"tcas_avail":false}}],"err":false}}}}}}"""
    private val uplink = """{"vdl2":{"app":{"name":"dumpvdl2","ver":"2.7.0"},"t":{"sec":1797242424,"usec":857267},"freq":136725000,"burst_len_octets":215,"hdr_bits_fixed":0,"octets_corrected_by_fec":0,"idx":3,"sig_level":-5.893446,"noise_level":-3.840913,"freq_skew":0.197118,"avlc":{"src":{"addr":"1F0001","type":"Ground station","status":"Airborne"},"dst":{"addr":"F00001","type":"Aircraft"},"cr":"Command","frame_type":"I","rseq":0,"sseq":0,"poll":false,"acars":{"err":false,"crc_ok":true,"more":false,"reassembly":"skipped","reg":".TEST01","mode":"2","label":"_d","blk_id":"A","ack":"!","msg_text":""}}}}"""

    private fun record(line: String): JSONObject {
        val out = Vdl2Adapter.adapt(line)
        assertTrue("$out", out is Datalink.Record)
        out as Datalink.Record
        assertEquals("vdl2", out.jsonType)
        assertNull(Vdl2Adapter.problem(out.json))
        return JSONObject(out.json)
    }

    /** [actual] has the fields of [expected] and no other, of equal values (numbers as numbers) */
    private fun sameJson(expected: String, actual: JSONObject) {
        val e = JSONObject(expected)
        assertEquals(e.keySet(), actual.keySet())
        for (k in e.keySet()) {
            val a = actual.get(k)
            when (val x = e.get(k)) {
                is JSONObject -> sameJson(x.toString(), a as JSONObject)
                is Number -> assertEquals(k, x.toDouble(), (a as Number).toDouble(), 1e-9)
                else -> assertEquals(k, x, a)
            }
        }
    }

    @Test fun anXidGivesTheAircraftsLocation() {
        val r = record(xid)
        sameJson(
            """{"address":"f00001","icao":true,"direction":"air_to_ground","airborne":true,"gs_address":"1f0001","freq_khz":136725,"rx_time_ms":1797242424857,"sig_level_db":-5.9,"noise_level_db":-3.8,"freq_skew_ppm":0.2,"fec_octets":0,"frame_type":"U","command":"XID","xid_type":"XID_CMD_LE","datalink_position":{"source":"xid","lat":0.1,"lon":0.2,"alt_ft":10000}}""",
            r,
        )
        assertEquals("last: VDL2 f00001", (Vdl2Adapter.adapt(xid) as Datalink.Record).summary)
    }

    @Test fun anAcarsMessageGivesItsIdentifiersNeverItsText() {
        val out = Vdl2Adapter.adapt(text) as Datalink.Record
        val r = JSONObject(out.json)
        assertEquals("TEST01", r.getString("registration"))
        assertEquals("TST001", r.getString("flight"))
        assertEquals("H1", r.getString("label"))
        assertEquals("1", r.getString("block_id"))
        assertEquals("2", r.getString("mode"))
        assertEquals("NAK", r.getString("ack"))  // dumpvdl2 prints a NAK as '!'
        assertEquals("I", r.getString("frame_type"))
        assertFalse(r.has("datalink_position"))
        assertEquals("last: VDL2 f00001 TEST01 TST001", out.summary)
        for (line in listOf(xid, text, adsc, uplink)) {
            val json = (Vdl2Adapter.adapt(line) as Datalink.Record).json
            for (banned in listOf("TEST MESSAGE", "NOT REAL", "TESTGSA", "msg_text", "msg_num", "arinc622", "reassembly")) {
                assertFalse("$banned in $json", json.contains(banned))
            }
        }
    }

    @Test fun anAdscReportIsADatalinkPosition() {
        val p = record(adsc).getJSONObject("datalink_position")
        sameJson("""{"source":"adsc","lat":0.123425,"lon":0.234489,"alt_ft":35000,"report_ts_s":0,"accuracy_nm":8}""", p)
        // only from a message whose CRC was good
        assertFalse(record(adsc.replace("\"msg_type\":\"adsc_msg\",\"crc_ok\":true", "\"msg_type\":\"adsc_msg\",\"crc_ok\":false")).has("datalink_position"))
        // libacars's -1: navigation lost, no accuracy
        assertFalse(record(adsc.replace("\"pos_accuracy_nm\":8.000000", "\"pos_accuracy_nm\":-1")).getJSONObject("datalink_position").has("accuracy_nm"))
        // outside the contract (a latitude past the pole): no position, the rest kept
        assertFalse(record(adsc.replace("\"lat\":0.123425", "\"lat\":91.5")).has("datalink_position"))
    }

    @Test fun anUplinkIsTheAircraftsWithoutPositionOrAirState() {
        val r = record(uplink)
        assertEquals("f00001", r.getString("address"))
        assertEquals("ground_to_air", r.getString("direction"))
        assertEquals("1f0001", r.getString("gs_address"))
        assertFalse(r.has("airborne"))
        assertFalse(r.has("flight"))
        assertEquals("_d", r.getString("label"))
        // an ADS-C report in an uplink is not the aircraft's own: never a position
        val withReport = uplink.replace(
            "\"msg_text\":\"\"",
            "\"msg_text\":\"\",\"arinc622\":{\"msg_type\":\"adsc_msg\",\"crc_ok\":true,\"adsc\":{\"tags\":[{\"basic_report\":{\"lat\":0.1,\"lon\":0.1,\"alt\":1000,\"ts_sec\":1.0}}]}}",
        )
        assertFalse(record(withReport).has("datalink_position"))
    }

    @Test fun framesWithoutAnAircraftAreSkipped() {
        // between ground stations
        val gsToGs = uplink.replace("\"dst\":{\"addr\":\"F00001\",\"type\":\"Aircraft\"}", "\"dst\":{\"addr\":\"1F0002\",\"type\":\"Ground station\"}")
        assertTrue(Vdl2Adapter.adapt(gsToGs) is Datalink.Skipped)
        // a ground station's GSIF, to all stations
        val gsif = xid.replace("\"src\":{\"addr\":\"F00001\",\"type\":\"Aircraft\",\"status\":\"Airborne\"},\"dst\":{\"addr\":\"1F0001\",\"type\":\"Ground station\"}", "\"src\":{\"addr\":\"1F0001\",\"type\":\"Ground station\",\"status\":\"On ground\"},\"dst\":{\"addr\":\"FFFFFF\",\"type\":\"All stations\"}")
            .replace("XID_CMD_LE", "GSIF")
        assertTrue(gsif != xid)
        assertTrue(Vdl2Adapter.adapt(gsif) is Datalink.Skipped)
        // a burst that dumpvdl2 could not read as AVLC
        assertTrue(Vdl2Adapter.adapt("""{"vdl2":{"t":{"sec":1,"usec":0},"freq":136725000,"sig_level":-10,"noise_level":-40,"freq_skew":0}}""") is Datalink.Skipped)
    }

    @Test fun linesThatAreNotDumpvdl2sAreRefused() {
        for (line in listOf("", "dumpvdl2 2.7.0", "{ not json", "[1,2]", """{"acars":{}}""")) {
            assertTrue(line, Vdl2Adapter.adapt(line) is Datalink.Refused)
        }
        // an aircraft address that is not 24 bits of hex
        for (bad in listOf("F0000G", "F0001", "000000", "F000011")) {
            assertTrue(bad, Vdl2Adapter.adapt(xid.replace("\"addr\":\"F00001\"", "\"addr\":\"$bad\"")) is Datalink.Refused)
        }
    }

    @Test fun badPartsOfAFrameAreLeftOut() {
        // a registration of characters no registration has, a flight id too long: not in the record
        val r = record(text.replace("\".TEST01\"", "\".TE<b>1\"").replace("\"TST001\"", "\"TST0001\""))
        assertFalse(r.has("registration"))
        assertFalse(r.has("flight"))
        // an ACARS part libacars could not read: nothing of it
        val e = record(text.replace("\"acars\":{\"err\":false", "\"acars\":{\"err\":true"))
        assertFalse(e.has("registration"))
        assertFalse(e.has("label"))
    }

    @Test fun theContractHoldsRecords() {
        val good = (Vdl2Adapter.adapt(xid) as Datalink.Record).json
        assertNull(Vdl2Adapter.problem(good))
        for (k in Vdl2Adapter.REQUIRED) assertTrue(k in Vdl2Adapter.FIELDS)
        val bad = mapOf(
            "\"address\":\"f00001\"" to "\"address\":\"F00001\"",
            "\"freq_khz\":136725" to "\"freq_khz\":1090000",
            "\"direction\":\"air_to_ground\"" to "\"direction\":\"sideways\"",
            "\"frame_type\":\"U\"" to "\"frame_type\":\"X\"",
            "\"sig_level_db\":-5.9" to "\"sig_level_db\":\"-5.9\"",
            "\"lat\":0.1" to "\"lat\":95",
            "\"xid_type\":\"XID_CMD_LE\"" to "\"xid_type\":\"XID_CMD_LE\",\"msg_text\":\"hello\"",
        )
        for ((from, to) in bad) {
            assertTrue(from, good.contains(from))
            assertNotNull(to, Vdl2Adapter.problem(good.replace(from, to)))
        }
        // air state only with a frame from the aircraft
        assertNotNull(Vdl2Adapter.problem(good.replace("\"direction\":\"air_to_ground\"", "\"direction\":\"ground_to_air\"")))
        // a position or a flight id only in a frame from the aircraft (contract-hostile #17)
        val noAir = good.replace("\"airborne\":true,", "").replace("\"direction\":\"air_to_ground\"", "\"direction\":\"ground_to_air\"")
        assertTrue(noAir != good && !noAir.contains("airborne"))
        assertNotNull(Vdl2Adapter.problem(noAir))
        assertNull(Vdl2Adapter.problem(JSONObject(noAir).apply { remove("datalink_position") }.toString()))
        assertNotNull(Vdl2Adapter.problem(JSONObject(noAir).apply { remove("datalink_position"); put("flight", "TST001") }.toString()))
        // icao is true: VDL2's aircraft addresses are ICAO ones (contract-hostile #22)
        assertNotNull(Vdl2Adapter.problem(good.replace("\"icao\":true", "\"icao\":false")))
    }

    @Test fun anUplinkNeverCarriesAPositionOrFlightId() {
        // an XID to the aircraft with a location in it (no ground station sends one): not the aircraft's report
        val toAircraft = xid.replace(
            "\"src\":{\"addr\":\"F00001\",\"type\":\"Aircraft\",\"status\":\"Airborne\"},\"dst\":{\"addr\":\"1F0001\",\"type\":\"Ground station\"}",
            "\"src\":{\"addr\":\"1F0001\",\"type\":\"Ground station\",\"status\":\"On ground\"},\"dst\":{\"addr\":\"F00001\",\"type\":\"Aircraft\"}",
        )
        assertTrue(toAircraft != xid)
        val r = record(toAircraft)
        assertEquals("ground_to_air", r.getString("direction"))
        assertFalse(r.has("datalink_position"))
        // a flight id in an ACARS message to the aircraft: not in the record
        val up = uplink.replace("\"blk_id\":\"A\"", "\"blk_id\":\"A\",\"flight\":\"TST001\"")
        assertTrue(up != uplink)
        assertFalse(record(up).has("flight"))
    }

    @Test fun numbersMissingOrNotFiniteNeverThrow() {
        // the three levels the contract has always: missing, null or a string, the line is refused
        for (key in listOf("sig_level", "noise_level", "freq_skew")) {
            val v = Regex("\"$key\":[-0-9.]+")
            for (to in listOf("\"$key\":null", "\"$key\":\"x\"", "\"${key}_not\":1")) {
                val line = xid.replace(v, to)
                assertTrue(line != xid)
                assertTrue("$key $to", Vdl2Adapter.adapt(line) is Datalink.Refused)
            }
        }
        // an XID location with a part missing or not a number: no position, the rest kept
        for ((from, to) in listOf("\"lat\":0.100000," to "", "\"lat\":0.100000" to "\"lat\":\"0.1\"", "\"lon\":0.200000" to "\"lon\":null", ",\"alt\":10000" to "")) {
            assertTrue(from, xid.contains(from))
            assertFalse(to, record(xid.replace(from, to)).has("datalink_position"))
        }
        // an ADS-C report likewise; its time stamp, when not a number, left out of it
        assertFalse(record(adsc.replace("\"lat\":0.123425,", "")).has("datalink_position"))
        assertFalse(record(adsc.replace("\"ts_sec\":0.000000", "\"ts_sec\":\"0\"")).getJSONObject("datalink_position").has("report_ts_s"))
        // a number past a double (an infinity, as a JSON parser may read 1e999): refused or left out, never thrown
        Vdl2Adapter.adapt(xid.replace("\"sig_level\":-5.893446", "\"sig_level\":1e999"))
        Vdl2Adapter.adapt(adsc.replace("\"lat\":0.123425", "\"lat\":-1e999"))
    }

    @Test fun recordsGoToKismetAsJsonReports() {
        val out = Vdl2Adapter.adapt(adsc) as Datalink.Record
        val fr = KismetV3.decode(KismetV3.jsonreport(3, out.jsonType, 1797242424, 857267, out.json))
        val j = fr[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
        assertEquals("vdl2", j[1L])
        assertEquals("f00001", JSONObject(j[4L] as String).getString("address"))
    }
}
