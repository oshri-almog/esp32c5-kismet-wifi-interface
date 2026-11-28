package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.kismet.KismetV3
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class UatAdapterTest {

    /**
     * Two records in the form the app's UAT decoder (native/uat.c) prints: the first from
     * dump978's sample data, the second the contract's example of a mode status (MOPS version 2)
     */
    private val airborne = """{"address":"a66ef1","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":37.453380,"lon":-122.096429,"nic":9,"alt_baro_ft":1000,"airground":"airborne_subsonic","ns_vel_kt":-99,"ew_vel_kt":65,"gs_kt":118,"track_deg":146,"vert_rate_fpm":-192,"vert_rate_src":"geo","utc_coupled":true}"""
    private val withCallsign = """{"address":"a8c2b1","address_qualifier":2,"address_type":"tisb_icao","icao":true,"relay":"tisb_or_adsr","payload_type":1,"freq_khz":978000,"rs_errors":1,"lat":37.5,"lon":-122.1,"nic":7,"alt_baro_ft":5000,"airground":"airborne_subsonic","tisb_site_id":3,"emitter_category":1,"emitter_category_code":"A1","callsign":"N123AB","emergency":0,"uat_version":2,"sil":3,"transmit_mso":12,"nac_p":9,"nac_v":1,"nic_baro":1,"uat_in":true,"es_in":false,"acas":true,"acas_ra_active":false,"ident":false,"atc_services":false,"alt_secondary_geo_ft":5100}"""

    @Test fun recordsPassAsTheyAre() {
        assertSame(airborne, UatAdapter.record(airborne))
        assertSame(withCallsign, UatAdapter.record(withCallsign))
        // and go to Kismet as JSON records of type uat978
        val fr = KismetV3.decode(KismetV3.jsonreport(3, UatAdapter.JSON_TYPE, 1790000000, 0, UatAdapter.record(airborne)!!))
        val j = fr[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
        assertEquals("uat978", j[1L])
        assertEquals(37.45338, JSONObject(j[4L] as String).getDouble("lat"), 1e-9)
    }

    @Test fun onlyTheContract() {
        // a field the contract does not have (free text, say) keeps the record from Kismet
        assertNull(UatAdapter.record(airborne.replace("\"utc_coupled\":true", "\"utc_coupled\":true,\"text\":\"hello\"")))
        assertNull(UatAdapter.record(airborne.replace("\"address\":\"a66ef1\",", "")))
        assertNull(UatAdapter.record(airborne.replace("a66ef1", "A66EF1")))
        assertNull(UatAdapter.record("-0b28c9e2b0a00b4b1d1e0c1b3e0a0e0;"))
        assertNull(UatAdapter.record("{ not json"))
        for (k in UatAdapter.REQUIRED) assertEquals(true, k in UatAdapter.FIELDS)
    }

    /**
     * A record is held to the contract's values and ranges too, not only its field names: the
     * review's record of names the contract has, every value outside it, would have gone to
     * Kismet. Each value alone keeps the record from Kismet, with why.
     */
    @Test fun valuesOutsideTheContractAreRefused() {
        val bad = mapOf(
            "\"address_type\":\"adsb_icao\"" to "\"address_type\":\"adsb_bogus\"",
            "\"relay\":\"none\"" to "\"relay\":\"via_mars\"",
            "\"payload_type\":0" to "\"payload_type\":99",
            "\"rs_errors\":0" to "\"rs_errors\":42",
            "\"nic\":9" to "\"nic\":99",
            "\"airground\":\"airborne_subsonic\"" to "\"airground\":\"flying\"",
            "\"gs_kt\":118" to "\"gs_kt\":-1",
            "\"track_deg\":146" to "\"track_deg\":720",
            "\"vert_rate_src\":\"geo\"" to "\"vert_rate_src\":\"guess\"",
            "\"lat\":37.453380" to "\"lat\":97.5",
            "\"freq_khz\":978000" to "\"freq_khz\":1090000",
            "\"utc_coupled\":true" to "\"utc_coupled\":1",
            "\"address_qualifier\":0" to "\"address_qualifier\":1",  // adsb_icao is qualifier 0's name
        )
        for ((from, to) in bad) {
            assertTrue(from, airborne.contains(from))
            val line = airborne.replace(from, to)
            assertNull(to, UatAdapter.record(line))
            assertNotNull(to, UatAdapter.problem(line))
        }
        assertNull(UatAdapter.problem(airborne))
        // the mode status's: a squawk that is not 4 octal digits, a call sign of other characters
        assertNull(UatAdapter.record(withCallsign.replace("\"callsign\":\"N123AB\"", "\"squawk\":\"TEST01\"")))
        assertNull(UatAdapter.record(withCallsign.replace("\"callsign\":\"N123AB\"", "\"squawk\":\"1289\"")))
        assertSame(withCallsign, UatAdapter.record(withCallsign).also { assertNotNull(it) })
        val squawk = withCallsign.replace("\"callsign\":\"N123AB\"", "\"squawk\":\"1200\"")
        assertSame(squawk, UatAdapter.record(squawk))
        assertNull(UatAdapter.record(withCallsign.replace("\"callsign\":\"N123AB\"", "\"callsign\":\"n123ab\"")))
        // base-40 codes 38-39, which dump978 names '.': no character of a call sign
        assertNull(UatAdapter.record(withCallsign.replace("\"callsign\":\"N123AB\"", "\"callsign\":\"N1.AB\"")))
        val spaced = withCallsign.replace("\"callsign\":\"N123AB\"", "\"callsign\":\"N1 AB\"")
        assertSame(spaced, UatAdapter.record(spaced))
        // no trailing space (dump978 trims the padding), and not of padding only (uat.c's callsign_ok)
        for (bad in listOf("N123AB ", "N123AB  ", " ", "        ", "N123AB12X")) {
            assertNull(bad, UatAdapter.record(withCallsign.replace("\"callsign\":\"N123AB\"", "\"callsign\":\"$bad\"")))
        }
        val eight = withCallsign.replace("\"callsign\":\"N123AB\"", "\"callsign\":\"N123AB12\"")
        assertSame(eight, UatAdapter.record(eight))
        assertNull(UatAdapter.record(withCallsign.replace("\"emergency\":0", "\"emergency\":8")))
    }

    /**
     * The mode-status flags of the frame's MOPS version: DO-282B's (version 2 and later) have
     * uat_in and es_in and no cdti or heading reference; DO-282A's (0 and 1) the other way round.
     * The site ID goes with the qualifiers of relayed targets (2, 3, 6), the UTC flag with the
     * others but 7.
     */
    @Test fun theFieldsOfTheVersionAndQualifier() {
        val v1 = withCallsign.replace("\"uat_version\":2", "\"uat_version\":1")
            .replace("\"uat_in\":true,\"es_in\":false,", "\"cdti\":true,")
            .replace("\"atc_services\":false", "\"atc_services\":false,\"ms_heading_ref\":\"magnetic\"")
        assertSame(v1, UatAdapter.record(v1))
        assertNull(UatAdapter.record(withCallsign.replace("\"uat_in\":true", "\"cdti\":true")))
        assertNull(UatAdapter.record(withCallsign.replace("\"atc_services\":false", "\"atc_services\":false,\"ms_heading_ref\":\"true\"")))
        assertNull(UatAdapter.record(v1.replace("\"cdti\":true", "\"uat_in\":true")))
        // a UAT version 2 flag without a mode status at all
        assertNull(UatAdapter.record(airborne.replace("\"utc_coupled\":true", "\"utc_coupled\":true,\"es_in\":true")))
        // an ADS-R target of a non-ICAO address (qualifier 6) has a site ID, not a UTC flag
        val adsr = airborne.replace("\"address_qualifier\":0,\"address_type\":\"adsb_icao\",\"icao\":true,\"relay\":\"none\"",
            "\"address_qualifier\":6,\"address_type\":\"adsr_other\",\"icao\":false,\"relay\":\"adsr\"")
        assertNull(UatAdapter.record(adsr))
        val site = adsr.replace("\"utc_coupled\":true", "\"tisb_site_id\":11")
        assertSame(site, UatAdapter.record(site))
        assertNull(UatAdapter.record(airborne.replace("\"utc_coupled\":true", "\"tisb_site_id\":11")))
        // a ground target's size: the A/V code's upper bounds
        val ground = """{"address":"d7e574","address_qualifier":1,"address_type":"adsb_other","icao":false,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":0.001802,"lon":-0.004334,"nic":8,"alt_baro_ft":0,"airground":"ground","gs_kt":12,"heading_deg":50,"heading_ref":"true","length_m":15.0,"width_m":23.0,"position_offset":false,"utc_coupled":true}"""
        assertSame(ground, UatAdapter.record(ground))
        assertNull(UatAdapter.record(ground.replace("\"width_m\":23.0", "\"width_m\":11.5")))
        assertNull(UatAdapter.record(ground.replace("\"gs_kt\":12", "\"gs_kt\":65535")))
        // a ground target whose frame has no longitudinal GPS offset: no position_offset
        val noOffset = ground.replace("\"position_offset\":false,", "")
        assertSame(noOffset, UatAdapter.record(noOffset))
    }

    /** Every field the contract has "always", as native/test/check.py requires them too */
    @Test fun theContractsAlwaysFields() {
        assertEquals(
            setOf("address", "address_qualifier", "address_type", "icao", "relay", "payload_type", "freq_khz", "rs_errors"),
            UatAdapter.REQUIRED,
        )
        assertNull(UatAdapter.record(airborne.replace("\"rs_errors\":0,", "")))
    }

    @Test fun summaries() {
        assertEquals("last: UAT a66ef1", UatAdapter.summary(airborne))
        assertEquals("last: UAT a8c2b1 N123AB, TIS-B/ADS-R", UatAdapter.summary(withCallsign))
        assertNull(UatAdapter.summary("1143 frames"))
    }
}
