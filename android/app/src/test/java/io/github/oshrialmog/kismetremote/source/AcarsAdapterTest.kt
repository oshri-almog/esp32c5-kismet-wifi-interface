package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AcarsAdapterTest {

    /**
     * Three messages as the app's acarsdec (v4.7, built from the pinned sources, -T for the
     * timestamp) printed them for a test signal: TEST identities (.TEST05, TST005), positions near
     * 0N 0E. A downlink with text, a downlink with an ADS-C basic report, and the ground's empty
     * acknowledgement. acarsdec prints a NAK as "ack":false.
     */
    private val text = """{"timestamp":1797242496.3017211,"station_id":"37e147c890aa","channel":0,"freq":131.550,"level":-4.2,"noise":-89.5,"error":0,"mode":"2","label":"H1","block_id":"1","ack":false,"tail":"TEST05","flight":"TST005","msgno":"M00A","text":"TEST MESSAGE 0 NOT REAL","assstat":"skipped","app":{"name":"acarsdec","ver":"4.7"}}"""
    private val adsc = """{"timestamp":1797242496.340822,"station_id":"37e147c890aa","channel":1,"freq":131.725,"level":-4.2,"noise":-113.3,"error":0,"mode":"2","label":"B6","block_id":"2","ack":false,"tail":"TEST05","flight":"TST005","msgno":"M01B","text":"/TESTGSA.ADS.TEST050700263801C3880E800406C16E","assstat":"out of sequence","libacars":{"arinc622":{"msg_type":"adsc_msg","crc_ok":true,"gs_addr":"TESTGSA","air_addr":".TEST05","adsc":{"tags":[{"basic_report":{"lat":0.209942,"lon":0.310020,"alt":33000,"ts_sec":1.000000,"pos_accuracy_nm":8.000000,"nav_redundancy":false,"tcas_avail":false}}],"err":false}}},"app":{"name":"acarsdec","ver":"4.7"}}"""
    private val uplink = """{"timestamp":1797242496.390696,"station_id":"37e147c890aa","channel":0,"freq":131.550,"level":-4.2,"noise":-80.7,"error":0,"mode":"2","label":"_d","block_id":"A","ack":false,"tail":"TEST05","assstat":"skipped","app":{"name":"acarsdec","ver":"4.7"}}"""

    private fun record(line: String): JSONObject {
        val out = AcarsAdapter.adapt(line, now = 1L)
        assertTrue("$out", out is Datalink.Record)
        out as Datalink.Record
        assertEquals("acars", out.jsonType)
        assertNull(AcarsAdapter.problem(out.json))
        return JSONObject(out.json)
    }

    @Test fun aDownlinkGivesItsIdentifiersNeverItsText() {
        val out = AcarsAdapter.adapt(text) as Datalink.Record
        val r = JSONObject(out.json)
        assertEquals(
            setOf("registration", "direction", "flight", "label", "block_id", "mode", "ack", "freq_khz", "rx_time_ms", "level_db", "noise_db", "errors"),
            r.keySet(),
        )
        assertEquals("TEST05", r.getString("registration"))
        assertEquals("downlink", r.getString("direction"))
        assertEquals("TST005", r.getString("flight"))
        assertEquals("H1", r.getString("label"))
        assertEquals("NAK", r.getString("ack"))
        assertEquals(131550L, r.getLong("freq_khz"))
        assertEquals(1797242496302L, r.getLong("rx_time_ms"))
        assertEquals(-4.2, r.getDouble("level_db"), 1e-9)
        assertEquals(0L, r.getLong("errors"))
        assertEquals("last: ACARS TEST05 TST005 H1", out.summary)
        for (line in listOf(text, adsc, uplink)) {
            val json = (AcarsAdapter.adapt(line) as Datalink.Record).json
            for (banned in listOf("TEST MESSAGE", "NOT REAL", "TESTGSA", "M00A", "M01B", "station_id", "libacars", "assstat")) {
                assertFalse("$banned in $json", json.contains(banned))
            }
        }
    }

    @Test fun anAdscReportIsADatalinkPosition() {
        val p = record(adsc).getJSONObject("datalink_position")
        assertEquals("adsc", p.getString("source"))
        assertEquals(0.209942, p.getDouble("lat"), 1e-9)
        assertEquals(0.31002, p.getDouble("lon"), 1e-9)
        assertEquals(33000L, p.getLong("alt_ft"))
        assertEquals(1.0, p.getDouble("report_ts_s"), 1e-9)
        assertEquals(8.0, p.getDouble("accuracy_nm"), 1e-9)
        assertFalse(record(adsc.replace("\"msg_type\":\"adsc_msg\",\"crc_ok\":true", "\"msg_type\":\"adsc_msg\",\"crc_ok\":false")).has("datalink_position"))
        assertFalse(record(adsc.replace("\"lon\":0.310020", "\"lon\":181.0")).has("datalink_position"))
    }

    @Test fun anUplinkHasNoFlightIdOrPosition() {
        val r = record(uplink)
        assertEquals("uplink", r.getString("direction"))
        assertEquals("_d", r.getString("label"))
        assertEquals("A", r.getString("block_id"))
        assertFalse(r.has("flight"))
        // what an uplink says of a position, a flight id: not the aircraft's own report
        val withMore = uplink.replace("\"tail\":\"TEST05\"", "\"tail\":\"TEST05\",\"flight\":\"TST005\",\"libacars\":" + JSONObject(adsc).getJSONObject("libacars"))
        val w = record(withMore)
        assertFalse(w.has("flight"))
        assertFalse(w.has("datalink_position"))
    }

    @Test fun theRegistrationIsTheKey() {
        // acarsdec strips the leading dots; the adapter takes them off too, and spaces
        assertEquals("TEST05", record(text.replace("\"tail\":\"TEST05\"", "\"tail\":\"..TEST05\"")).getString("registration"))
        // no registration, or one of characters no registration has: nothing for Kismet
        for (bad in listOf("", ".......", "TE ST05", "TEST<05>", "TEST0005")) {
            assertTrue(bad, AcarsAdapter.adapt(text.replace("\"tail\":\"TEST05\"", "\"tail\":\"$bad\"")) is Datalink.Skipped)
        }
        assertTrue(AcarsAdapter.adapt(text.replace(",\"tail\":\"TEST05\"", "")) is Datalink.Skipped)
    }

    @Test fun linesThatAreNotAcarsdecsAreRefused() {
        for (line in listOf("", "acarsdec 4.7", "{ not json", "[1]", """{"vdl2":{}}""")) {
            assertTrue(line, AcarsAdapter.adapt(line) is Datalink.Refused)
        }
        // a frequency off the band: outside the contract
        assertTrue(AcarsAdapter.adapt(text.replace("\"freq\":131.550", "\"freq\":1090.0")) is Datalink.Refused)
    }

    @Test fun aNoiseLevelOutsideTheContractIsLeftOut() {
        // acarsdec printed -168.0 for a generated file with no noise in it
        val r = record(text.replace("\"noise\":-89.5", "\"noise\":-168.0"))
        assertFalse(r.has("noise_db"))
        assertEquals(-4.2, r.getDouble("level_db"), 1e-9)
    }

    @Test fun aTimestampIsTheDecodersOrNow() {
        assertEquals(1L, record(text.replace("\"timestamp\":1797242496.3017211,", "")).getLong("rx_time_ms"))
    }

    @Test fun numbersMissingOrNotFiniteNeverThrow() {
        // the level the contract has always: missing, or null (cJSON's non-finite number), the line is refused
        for (to in listOf("\"level\":null,", "\"level\":\"x\",", "")) {
            assertTrue(to, AcarsAdapter.adapt(text.replace("\"level\":-4.2,", to)) is Datalink.Refused)
        }
        // the noise, the frequency, the time: left out, refused, now
        assertFalse(record(text.replace("\"noise\":-89.5", "\"noise\":null")).has("noise_db"))
        assertTrue(AcarsAdapter.adapt(text.replace("\"freq\":131.550", "\"freq\":null")) is Datalink.Refused)
        assertEquals(1L, record(text.replace("\"timestamp\":1797242496.3017211", "\"timestamp\":\"x\"")).getLong("rx_time_ms"))
        // an ADS-C report with a part missing or not a number: no position; its time stamp left out of it
        assertFalse(record(adsc.replace("\"lat\":0.209942,", "")).has("datalink_position"))
        assertFalse(record(adsc.replace("\"alt\":33000", "\"alt\":null")).has("datalink_position"))
        assertFalse(record(adsc.replace("\"ts_sec\":1.000000", "\"ts_sec\":\"1\"")).getJSONObject("datalink_position").has("report_ts_s"))
        // a number past a double: refused or left out, never thrown
        AcarsAdapter.adapt(text.replace("\"level\":-4.2", "\"level\":1e999"))
        AcarsAdapter.adapt(adsc.replace("\"lat\":0.209942", "\"lat\":1e999"))
    }

    @Test fun theContractHoldsRecords() {
        val good = (AcarsAdapter.adapt(adsc) as Datalink.Record).json
        assertNull(AcarsAdapter.problem(good))
        for (k in AcarsAdapter.REQUIRED) assertTrue(k in AcarsAdapter.FIELDS)
        val bad = listOf(
            "\"registration\":\"TEST05\"" to "\"registration\":\"test05\"",
            "\"direction\":\"downlink\"" to "\"direction\":\"uplink\"",  // with a flight id and a position
            "\"label\":\"B6\"" to "\"label\":\"B66\"",
            "\"freq_khz\":131725" to "\"freq_khz\":-1",
            "\"source\":\"adsc\"" to "\"source\":\"xid\",\"x\":1",
            "\"source\":\"adsc\"" to "\"source\":\"xid\"",  // VHF ACARS has no XID (contract-hostile #28)
            "\"label\":\"B6\"" to "\"label\":\"B6\",\"text\":\"hello\"",
        )
        for ((from, to) in bad) {
            assertTrue(from, good.contains(from))
            assertNotNull(to, AcarsAdapter.problem(good.replace(from, to)))
        }
    }
}
