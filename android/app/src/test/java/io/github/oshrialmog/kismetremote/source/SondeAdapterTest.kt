package io.github.oshrialmog.kismetremote.source

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * kr-sonde's lines into RADIOSONDE records. The decoders' frames below are in each decoder's own
 * printf format (rs1729/RS at the pinned commit), with made-up values.
 */
class SondeAdapterTest {
    /** 2026-11-23 12:00:00 UTC, the phone's clock for the iMet-4s' dates */
    private val noon = 1_795_435_200_000L

    private fun kr(type: String, decoder: String, freq: Long, json: String) =
        """{"kr":"frame","freq_hz":$freq,"type":"$type","decoder":"$decoder","snr_db":23.4,"t":61.20,"json":$json}"""

    private val rs41 = kr(
        "RS41", "rs41mod", 405_300_054,
        """{ "type": "RS41", "frame": 5052, "id": "S1234567", "datetime": "2026-11-23T11:32:18.999Z", "lat": 32.66937, "lon": 35.87883, "alt": 28560.22311, "vel_h": 17.55852, "heading": 267.70507, "vel_v": 6.83796, "sats": 8, "bt": 65535, "batt": 2.70, "temp": -54.3, "humidity": 12.1, "pressure": 15.02, "subtype": "RS41-SGP", "aux": "0501A3FF", "tx_frequency": 405300, "rs41_mainboard": "RSM414", "rs41_mainboard_fw": 20506, "ref_datetime": "GPS", "ref_position": "GPS" }""",
    )
    private val dfm = kr(
        "DFM", "dfm09mod", 403_000_000,
        """{ "type": "DFM", "frame": 41530, "id": "DFM-123456", "datetime": "2026-11-23T11:32:10.000Z", "lat": 32.10000, "lon": 35.20000, "alt": 1234.50000, "vel_h": 5.10000, "heading": 90.00000, "vel_v": 4.90000, "sats": 9, "batt": 5.41, "temp": 12.3, "subtype": "0xA:DFM09P", "ref_datetime": "UTC", "ref_position": "GPS" }""",
    )
    private val m20 = kr(
        "M20", "m10m20mod", 404_000_000,
        """{ "type": "M20", "frame": 7720, "id": "M20-105-1-12345", "datetime": "2026-11-23T11:32:10.000Z", "lat": 32.20000, "lon": 35.10000, "alt": 9876.00000, "vel_h": 10.00000, "heading": 180.00000, "vel_v": -3.00000, "temp": -20.5, "humidity": 45.0, "pressure": 300.25, "batt": 3.02, "subtype": "0x20", "ref_datetime": "GPS", "ref_position": "GPS" }""",
    )
    private val imet4 = kr(
        "IMET4", "imet4iq", 401_994_200,
        """{ "type": "IMET", "frame": 812, "id": "iMet", "datetime": "11:32:10Z", "lat": 31.92000, "lon": 34.71000, "alt": 5432, "sats": 10, "temp": -12.34, "humidity": 33.21, "pressure": 512.30, "batt": 5.1, "ref_datetime": "GPS", "ref_position": "MSL" }""",
    )
    private val imet54 = kr(
        "IMET54", "imet54mod", 405_000_000,
        """{ "type": "IMET5", "frame": 41530, "id": "IMET5-55667788", "datetime": "11:32:10.000Z", "lat": 32.00000, "lon": 35.00000, "alt": 2222.00000, "temp": 1.5, "humidity": 80.0, "subtype": "IMET54", "ref_datetime": "UTC", "ref_position": "MSL" }""",
    )
    private val mts01 = kr(
        "MTS01", "mts01mod", 402_500_000,
        """{ "type": "MTS01", "frame": 77, "id": "MTS01-10010365", "datetime": "2026-11-23T11:32:10.000Z", "lat": 35.10000, "lon": 33.30000, "alt": 3333.00000, "vel_h": 7.00000, "heading": 300.00000, "batt": 3.10, "temp": -2.0, "ref_datetime": "UTC", "ref_position": "MSL" }""",
    )

    /**
     * An RS41-SGM's frame, encrypted, as rs41mod prints it (rs41mod.c:2305-2390): the sonde sends
     * its own block in place of the GPS, which is never decoded, so the GPS fields are those of
     * gpx_t gpx = {0}: zeros, and a date of 0000-00-00.
     */
    private val rs41sgm = kr(
        "RS41", "rs41mod", 403_000_100,
        """{ "type": "RS41", "frame": 4321, "id": "T2310123", "datetime": "0000-00-00T00:00:00.000Z", "lat": 0.00000, "lon": 0.00000, "alt": 0.00000, "vel_h": 0.00000, "heading": 0.00000, "vel_v": 0.00000, "sats": 0, "bt": 65535, "batt": 2.90, "subtype": "RS41-SGM", "encrypted": true, "rs41_mainboard": "RSM414", "rs41_mainboard_fw": 20506, "tx_frequency": 403000, "ref_datetime": "GPS", "ref_position": "GPS" }""",
    )

    private fun records(line: String, rfsensor: Boolean = false) =
        SondeAdapter(rfsensor) { noon }.adapt(line).filterIsInstance<SondeAdapter.Record>()

    private fun one(line: String): JSONObject = one(SondeAdapter { noon }, line)

    private fun one(a: SondeAdapter, line: String): JSONObject {
        val r = a.adapt(line).filterIsInstance<SondeAdapter.Record>().single()
        assertEquals("RADIOSONDE", r.jsonType)
        val o = JSONObject(r.json)
        for (k in o.keys()) assertTrue("$k is not in the contract", k in SondeAdapter.FIELDS)
        return o
    }

    @Test fun rs41() {
        val o = one(rs41)
        assertEquals("S1234567", o.getString("serial"))
        assertEquals("RS41", o.getString("type"))
        assertEquals("RS41-SGP", o.getString("subtype"))
        assertEquals("rs41mod", o.getString("decoder"))
        assertEquals(405_300_054L, o.getLong("freq_hz"))
        assertEquals(23.4, o.getDouble("snr_db"), 1e-9)
        assertEquals(5052L, o.getLong("frame"))
        assertEquals("2026-11-23T11:32:18.999Z", o.getString("datetime"))
        assertEquals("GPS", o.getString("datetime_ref"))
        assertEquals(32.66937, o.getDouble("lat"), 1e-9)
        assertEquals(35.87883, o.getDouble("lon"), 1e-9)
        assertEquals(28560.22311, o.getDouble("alt_m"), 1e-6)
        assertEquals("GPS", o.getString("position_ref"))
        assertEquals(17.55852, o.getDouble("vel_h_ms"), 1e-9)
        assertEquals(6.83796, o.getDouble("vel_v_ms"), 1e-9)
        assertEquals(267.70507, o.getDouble("heading_deg"), 1e-9)
        assertEquals(-54.3, o.getDouble("temp_c"), 1e-9)
        assertEquals(12.1, o.getDouble("humidity_pct"), 1e-9)
        assertEquals(15.02, o.getDouble("pressure_hpa"), 1e-9)
        assertEquals(8, o.getInt("sats"))
        assertEquals(2.7, o.getDouble("batt_v"), 1e-9)
        assertFalse(o.has("encrypted"))  // an RS41-SGP: rs41mod says nothing of encryption
        assertEquals(405300, o.getInt("tx_freq_khz"))
        // a burst timer of 65535 is none running; the auxiliary payload and the configuration stay out
        assertFalse(o.has("burst_timer_s"))
        assertFalse(o.has("aux"))
        assertFalse(o.has("rs41_mainboard"))
        assertFalse(o.has("serial_derived"))
    }

    @Test fun aBurstTimerThatRuns() {
        val o = one(rs41.replace("\"bt\": 65535", "\"bt\": 7200"))
        assertEquals(7200, o.getInt("burst_timer_s"))
    }

    @Test fun anEncryptedRs41SendsNoneOfItsPlaceholders() {
        val o = one(rs41sgm)
        assertEquals("T2310123", o.getString("serial"))
        assertEquals("RS41-SGM", o.getString("subtype"))
        assertTrue(o.getBoolean("encrypted"))
        assertEquals(4321L, o.getLong("frame"))
        assertEquals(2.9, o.getDouble("batt_v"), 1e-9)
        assertEquals(403000, o.getInt("tx_freq_khz"))
        // no position, altitude, speeds, heading or satellites, and no date: absent, never 0
        for (k in listOf("lat", "lon", "alt_m", "position_ref", "vel_h_ms", "vel_v_ms", "heading_deg", "sats", "datetime", "datetime_ref", "burst_timer_s")) {
            assertFalse(k, o.has(k))
        }
        // an RS41-SGM that does not encrypt: its GPS is real, and kept
        val open = one(
            rs41.replace("\"subtype\": \"RS41-SGP\"", "\"subtype\": \"RS41-SGM\", \"encrypted\": false"),
        )
        assertFalse(open.getBoolean("encrypted"))
        assertEquals(32.66937, open.getDouble("lat"), 1e-9)
        assertEquals(28560.22311, open.getDouble("alt_m"), 1e-6)
        assertEquals(8, open.getInt("sats"))
    }

    @Test fun realDatetimesOnly() {
        assertTrue(SondeAdapter.validDatetime("2026-11-23T11:32:18.999Z"))
        assertTrue(SondeAdapter.validDatetime("2026-11-23T11:32:18Z"))
        assertTrue(SondeAdapter.validDatetime("11:32:10Z"))
        assertTrue(SondeAdapter.validDatetime("11:32:10.000Z"))
        assertFalse(SondeAdapter.validDatetime("0000-00-00T00:00:00.000Z"))
        assertFalse(SondeAdapter.validDatetime("2026-13-01T00:00:00.000Z"))
        assertFalse(SondeAdapter.validDatetime("1980-01-06T00:00:00.000Z"))
        assertFalse(SondeAdapter.validDatetime("25:00:00Z"))
        assertFalse(SondeAdapter.validDatetime(""))
        // on the calendar: not a 30 February, a 31 April or a 29 February of a common year
        assertFalse(SondeAdapter.validDatetime("2026-02-30T12:00:00.000Z"))
        assertFalse(SondeAdapter.validDatetime("2026-04-31T12:00:00.000Z"))
        assertFalse(SondeAdapter.validDatetime("2026-02-29T12:00:00Z"))
        assertTrue(SondeAdapter.validDatetime("2028-02-29T12:00:00Z"))
        assertTrue(SondeAdapter.validDatetime("2026-12-31T23:59:60Z"))  // a leap second
    }

    @Test fun aDateNotOnTheCalendarIsNotSent() {
        val o = one(dfm.replace("2026-11-23T11:32:10.000Z", "2026-02-30T11:32:10.000Z"))
        assertFalse(o.has("datetime"))
        assertFalse(o.has("datetime_ref"))
        assertEquals("DFM-123456", o.getString("serial"))  // the frame is sent, without its date
    }

    @Test fun everyDecoder() {
        val d = one(dfm)
        assertEquals("DFM-123456", d.getString("serial"))
        assertEquals("0xA:DFM09P", d.getString("subtype"))
        assertEquals(5.41, d.getDouble("batt_v"), 1e-9)
        assertFalse(d.has("humidity_pct"))
        val m = one(m20)
        assertEquals("M20-105-1-12345", m.getString("serial"))
        assertEquals(-3.0, m.getDouble("vel_v_ms"), 1e-9)
        assertEquals(300.25, m.getDouble("pressure_hpa"), 1e-9)
        val i = one(imet4)
        // no serial from the sonde: one of its frequency to 100 kHz and its switch-on time, 11:32:10
        // less 812 frames of a second, in GPS time (imet4iq's ref_datetime), less the 18 s GPS
        // time is ahead of UTC: 11:18:20 UTC
        assertEquals("IMET4-402.0-20261123T111820Z", i.getString("serial"))
        assertTrue(i.getBoolean("serial_derived"))
        assertEquals("IMET4", i.getString("type"))
        assertEquals("11:32:10Z", i.getString("datetime"))
        assertEquals(5432.0, i.getDouble("alt_m"), 1e-9)
        assertEquals("MSL", i.getString("position_ref"))
        val i5 = one(imet54)
        assertEquals("IMET5-55667788", i5.getString("serial"))
        assertEquals("IMET54", i5.getString("subtype"))
        val t = one(mts01)
        assertEquals("MTS01-10010365", t.getString("serial"))
        assertEquals(300.0, t.getDouble("heading_deg"), 1e-9)
    }

    @Test fun valuesADecoderGivesForNone() {
        // below absolute zero, no humidity, no pressure, no position yet, nan
        val line = rs41.replace("\"temp\": -54.3", "\"temp\": -273.2").replace("\"humidity\": 12.1", "\"humidity\": -1.0")
            .replace("\"pressure\": 15.02", "\"pressure\": 0.00").replace("\"lat\": 32.66937, \"lon\": 35.87883", "\"lat\": 0.00000, \"lon\": 0.00000")
            .replace("\"vel_v\": 6.83796", "\"vel_v\": nan").replace("\"heading\": 267.70507", "\"heading\": -nan")
        val o = one(line)
        for (k in listOf("temp_c", "humidity_pct", "pressure_hpa", "lat", "lon", "vel_v_ms", "heading_deg")) assertFalse(k, o.has(k))
        // a position of 0, 0 is no fix: what goes with it is not sent either
        for (k in listOf("alt_m", "position_ref", "vel_h_ms", "sats")) assertFalse(k, o.has(k))
        assertEquals("S1234567", o.getString("serial"))
    }

    /** iMet-4 frames: [freq] as kr-sonde measured it, [time] and [frame] as imet4iq printed them */
    private fun imet(freq: Long, time: String, frame: Int) = kr(
        "IMET4", "imet4iq", freq,
        """{ "type": "IMET", "frame": $frame, "id": "iMet", "datetime": "$time", "lat": 31.92000, "lon": 34.71000, "alt": 5432, "sats": 10, "temp": -12.34, "humidity": 33.21, "pressure": 512.30, "batt": 5.1, "ref_datetime": "GPS", "ref_position": "MSL" }""",
    )

    @Test fun anImet4KeepsItsNameAsItsFrequencyIsMeasuredAgain() {
        val a = SondeAdapter { noon }
        val first = one(a, imet(401_994_200, "11:32:10Z", 812)).getString("serial")
        assertEquals("IMET4-402.0-20261123T111820Z", first)
        // found again after a loss, a restart of kr-sonde or a window revisit: each detection
        // measures the frequency anew (across a kHz boundary, and drifting), the frames go on
        assertEquals(first, one(a, imet(401_999_700, "11:34:40Z", 962)).getString("serial"))
        assertEquals(first, one(a, imet(402_000_300, "11:40:01Z", 1283)).getString("serial"))
        assertEquals(first, one(a, imet(402_008_500, "12:05:00Z", 2782)).getString("serial"))
        // a frame whose time is a second off its count
        assertEquals(first, one(a, imet(402_008_500, "12:05:02Z", 2783)).getString("serial"))
        // another iMet-4 on the same frequency, switched on later: another sonde
        val other = one(a, imet(401_994_200, "11:32:10Z", 100)).getString("serial")
        assertEquals("IMET4-402.0-20261123T113012Z", other)
        // and one on 404.0 MHz switched on with the first: another sonde too
        assertEquals("IMET4-404.0-20261123T111820Z", one(a, imet(404_000_400, "11:32:10Z", 812)).getString("serial"))
        // the same name from another adapter (the app started again): it is made of the sonde alone
        assertEquals(first, one(SondeAdapter { noon }, imet(402_008_500, "12:05:00Z", 2782)).getString("serial"))
    }

    @Test fun anImet4SwitchedOnBeforeMidnight() {
        // the phone at 00:10 UTC on the 24th; the sonde's time 23:59:00 GPS, 1800 frames: on at
        // 23:29:00 GPS on the 23rd, 23:28:42 UTC
        val a = SondeAdapter { noon + 12 * 3_600_000L + 600_000L }
        assertEquals("IMET4-402.0-20261123T232842Z", one(a, imet(402_000_000, "23:59:00Z", 1800)).getString("serial"))
        // its time past midnight, frames on: the same sonde
        assertEquals("IMET4-402.0-20261123T232842Z", one(a, imet(402_000_000, "00:01:00Z", 1920)).getString("serial"))
    }

    /**
     * An iMet-4 in the air at 00:00 UTC (every 00Z sounding): its GPS time passes midnight 18 s
     * before the phone's UTC clock does, and longer before a phone whose clock lags. One frame a
     * second across it, the phone's clock going on with the frames: one name throughout, dated
     * the day it was switched on. Its time of day is put in UTC before it is given a date.
     */
    @Test fun anImet4AcrossUtcMidnight() {
        // on at 23:42:42 UTC on the 23rd (23:43:00 GPS); frame 1000 at 23:59:40 GPS
        val midnight = noon + 12 * 3_600_000L  // 2026-11-24 00:00:00 UTC
        for (lagS in listOf(0L, 40L, 300L)) {  // a phone clock right, 40 s and 5 min behind
            var clock = 0L
            val a = SondeAdapter { clock }
            val names = mutableSetOf<String>()
            for (f in 0..400) {
                val gps = (23 * 3600L + 59 * 60L + 40L + f) % 86_400L
                val time = String.format(java.util.Locale.US, "%02d:%02d:%02dZ", gps / 3600, gps / 60 % 60, gps % 60)
                // the phone's UTC: the true UTC (GPS less 18 s), less its lag
                clock = midnight + (-20L + f - 18L - lagS) * 1000L
                names += one(a, imet(402_000_000, time, 1000 + f)).getString("serial")
            }
            assertEquals("a phone $lagS s behind", setOf("IMET4-402.0-20261123T234242Z"), names)
        }
        // the frame of the finding: the phone at 23:59:43 UTC, the sonde at 00:00:01 GPS
        val a = SondeAdapter { midnight - 17_000L }
        assertEquals("IMET4-402.0-20261123T234300Z", one(a, imet(402_000_000, "23:59:59Z", 1001)).getString("serial"))
        assertEquals("IMET4-402.0-20261123T234300Z", one(a, imet(402_000_000, "00:00:00Z", 1002)).getString("serial"))
        assertEquals("IMET4-402.0-20261123T234300Z", one(a, imet(402_000_000, "00:00:01Z", 1003)).getString("serial"))
    }

    /** The name's "Z" is UTC: a time in the GPS scale loses the 18 s it runs ahead; one in UTC keeps its own */
    @Test fun anImet4sNameIsInUtc() {
        assertEquals(18L, SondeAdapter.GPS_UTC_S)
        val gps = one(SondeAdapter { noon }, imet(402_000_000, "11:32:10Z", 812))
        assertEquals("IMET4-402.0-20261123T111820Z", gps.getString("serial"))
        assertEquals("GPS", gps.getString("datetime_ref"))
        // the frame's own time is sent as the decoder gave it, its scale named
        assertEquals("11:32:10Z", gps.getString("datetime"))
        val utc = one(SondeAdapter { noon }, imet(402_000_000, "11:32:10Z", 812).replace("\"ref_datetime\": \"GPS\"", "\"ref_datetime\": \"UTC\""))
        assertEquals("IMET4-402.0-20261123T111838Z", utc.getString("serial"))
        // no time at all: the frequency to the kHz alone
        val none = one(SondeAdapter { noon }, imet(401_994_200, "", 812))
        assertEquals("IMET4-401994", none.getString("serial"))
    }

    @Test fun aFrameWithoutItsSerialIsNotARecord() {
        val out = SondeAdapter().adapt(rs41.replace("\"id\": \"S1234567\"", "\"id\": \"\""))
        assertTrue(out.none { it is SondeAdapter.Record })
        assertTrue(out.single() is SondeAdapter.Log)
        // dfm09mod's placeholder until the serial is whole
        assertTrue(SondeAdapter().adapt(dfm.replace("DFM-123456", "DFM-xxxxxxxx")).none { it is SondeAdapter.Record })
    }

    /** freq_hz in the contract's range (393-413 MHz), or the frame is not sent: say a --channel 433M of the card's */
    @Test fun aFrameOutsideTheContractsFrequenciesIsNotARecord() {
        for (hz in listOf(392_999_999L, 413_000_001L, 433_920_000L, 0L)) {
            val out = SondeAdapter().adapt(rs41.replace("\"freq_hz\":405300054", "\"freq_hz\":$hz"))
            assertTrue("$hz", out.none { it is SondeAdapter.Record })
            // a Problem: the card's warning line says why nothing reaches Kismet, not "decoding" alone
            assertTrue("$hz", (out.single() as SondeAdapter.Problem).text.contains("outside the 393.000-413.000 MHz"))
        }
        for (hz in listOf(393_000_000L, 394_050_000L, 411_950_000L, 413_000_000L)) {
            assertEquals(hz, one(rs41.replace("\"freq_hz\":405300054", "\"freq_hz\":$hz")).getLong("freq_hz"))
        }
        // sats: 0 or more, as the contract gives it
        assertFalse(one(rs41.replace("\"sats\": 8", "\"sats\": -1")).has("sats"))
        assertEquals(8, one(rs41).getInt("sats"))
    }

    @Test fun theInterimRfsensorRecord() {
        assertEquals(1, records(rs41).size)
        val both = records(rs41, rfsensor = true)
        assertEquals(listOf("RADIOSONDE", "RTL433"), both.map { it.jsonType })
        val o = JSONObject(both[1].json)
        assertEquals("RS41", o.getString("model"))
        assertEquals("S1234567", o.getString("id"))
        assertEquals(405.300054, o.getDouble("freq"), 1e-9)
        assertEquals(-54.3, o.getDouble("temperature_C"), 1e-9)
        assertEquals(12, o.getInt("humidity"))
        // nothing that would make it a weather station in Kismet's RFSENSOR phy, and no position
        for (k in listOf("speed", "direction_deg", "gust", "lat", "lon")) assertFalse(k, o.has(k))
    }

    @Test fun retunesAndStatus() {
        val a = SondeAdapter()
        assertEquals(SondeAdapter.Tune(402_150_000), a.adapt("""{"kr":"tune","freq_hz":402150000,"t":5.00}""").first())
        val scan = a.adapt("""{"kr":"scan","window_hz":404500000,"noise_db":43.9,"peaks":[{"freq_hz":405300000,"snr_db":42.1}],"detecting":1,"channels":0,"t":5.00}""")
        assertEquals(SondeAdapter.Status("scanning 404.500 MHz, peaks 405.300 (42 dB)"), scan.filterIsInstance<SondeAdapter.Status>().single())
        // with a sonde being decoded, a scan leaves the card alone
        assertTrue(a.adapt("""{"kr":"scan","window_hz":404500000,"noise_db":43.9,"peaks":[],"detecting":0,"channels":1,"t":10.00}""").none { it is SondeAdapter.Status })
        val detect = a.adapt("""{"kr":"detect","freq_hz":405300054,"type":"RS41","detected":"RS41","score":-0.972,"offset_hz":54.3,"decoder":"rs41mod","t":6.08}""")
        assertEquals(SondeAdapter.Status("RS41 at 405.300 MHz, decoding"), detect.filterIsInstance<SondeAdapter.Status>().single())
        assertTrue(a.adapt("""{"kr":"detect","freq_hz":403100000,"type":null,"decoder":null,"t":4.00}""").all { it is SondeAdapter.Log })
        val lost = a.adapt("""{"kr":"lost","freq_hz":405300054,"type":"RS41","frames":35,"dropped":0,"reason":"no frame for 120 s","t":400.00}""")
        assertEquals(SondeAdapter.Status("lost the RS41 at 405.300 MHz: no frame for 120 s"), lost.filterIsInstance<SondeAdapter.Status>().single())
        assertNull(a.lastSonde)
        a.adapt(rs41)
        assertEquals("last: RS41 S1234567 at 405.300 MHz, frame 5052, 28560 m", a.lastSonde)
        // kr-sonde's start, the first or after a restart: the card says where it is now, not what
        // the last run did
        val start = a.adapt("""{"kr":"start","rate":2400000,"window_hz":402940000,"windows":[404850000,402940000],"usable_hz":950000,"never":[403200000],"first_frame_s":30,"stage_taps":[135,63]}""")
        assertEquals(SondeAdapter.Status("scanning 402.940 MHz"), start.filterIsInstance<SondeAdapter.Status>().single())
        // an error of kr-sonde's (a decoder it could not start) is a problem for Kismet's messages,
        // not a line of the debug log alone
        val error = a.adapt("""{"kr":"error","message":"cannot start rs41mod: Too many open files"}""")
        assertEquals(SondeAdapter.Problem("kr-sonde: cannot start rs41mod: Too many open files"), error.filterIsInstance<SondeAdapter.Problem>().single())
        assertEquals(SondeAdapter.Status("error: cannot start rs41mod: Too many open files"), error.filterIsInstance<SondeAdapter.Status>().single())
    }

    /*
     * Frames without a fix, as the decoders print them: kr-sonde's lines from the native tests'
     * run of radiosonde_auto_rx's samples (native/build/host/work/mixB.kr, mixA.kr), whole.
     */
    /** m10m20mod's M10 with no fix: 90 N, 0 E (its GPS's empty 0x40000000), 150 m, no satellites, the GPS week 2048 date */
    private val m10NoFix = """{"kr":"frame","freq_hz":403999993,"type":"M10","decoder":"m10m20mod","snr_db":36.4,"t":6.44,"json":{ "type": "M10", "frame": 1238630418, "id": "M10-803-2-10732", "datetime": "2019-04-07T00:00:00.000Z", "lat": 90.00000, "lon": 0.00000, "alt": 150.00000, "vel_h": 0.00000, "heading": 0.00000, "vel_v": 0.00000, "sats": 0, "aprsid": "ME83222DC", "batt": 5.73, "temp": 23.6, "rawid": "M10_021483DC22", "subtype": "0x9F", "ref_datetime": "UTC", "ref_position": "GPS", "gpsutc_leapsec": 18 }}"""
    /** imet4iq's iMet-4 with no satellites: a position the GPS packet holds, 1,300 km from the sonde (Adelaide), 10 km up at 1002 hPa */
    private val imet4NoFix = """{"kr":"frame","freq_hz":405149797,"type":"IMET4","decoder":"imet4iq","snr_db":36.7,"t":6.63,"json":{ "type": "IMET", "frame": 80, "id": "iMet", "datetime": "05:37:51Z", "lat": -44.20313, "lon": 124.10193, "alt": 10377, "sats": 0, "temp": 26.39, "humidity": 39.20, "pressure": 1001.85, "batt": 6.0, "ref_datetime": "GPS", "ref_position": "MSL" }}"""
    /** the same iMet-4's first frame (the decoder alone's, imet4.ref): 0, 0 */
    private val imet4Zero = """{"kr":"frame","freq_hz":405149797,"type":"IMET4","decoder":"imet4iq","snr_db":36.7,"t":5.63,"json":{ "type": "IMET", "frame": 75, "id": "iMet", "datetime": "05:37:46Z", "lat": 0.00000, "lon": 0.00000, "alt": -17, "sats": 0, "temp": 26.43, "humidity": 39.10, "pressure": 1001.87, "batt": 6.0, "ref_datetime": "GPS", "ref_position": "MSL" }}"""
    private val gpsGroup = listOf("lat", "lon", "alt_m", "position_ref", "vel_h_ms", "vel_v_ms", "heading_deg", "sats")

    @Test fun anM10WithoutAFixSendsNoPositionNorItsPlaceholderDate() {
        val o = one(m10NoFix)
        for (k in gpsGroup + listOf("datetime", "datetime_ref")) assertFalse(k, o.has(k))
        assertEquals("M10-803-2-10732", o.getString("serial"))
        assertEquals("M10", o.getString("type"))
        assertEquals(1238630418L, o.getLong("frame"))
        assertEquals(23.6, o.getDouble("temp_c"), 1e-9)
        assertEquals(5.73, o.getDouble("batt_v"), 1e-9)
        assertEquals("0x9F", o.getString("subtype"))
        assertEquals(SondeAdapter.NoFix.M10, SondeAdapter.noFix(JSONObject(m10NoFix).getJSONObject("json"), 90.0, 0.0))
        // the GPS's empty position alone, satellites or none
        assertFalse(one(m10NoFix.replace("\"sats\": 0", "\"sats\": 3")).has("lat"))
        // an M10 with a fix keeps it all
        val fix = one(
            m10NoFix.replace("\"lat\": 90.00000, \"lon\": 0.00000, \"alt\": 150.00000", "\"lat\": 32.10000, \"lon\": 34.90000, \"alt\": 8123.40000")
                .replace("\"sats\": 0", "\"sats\": 7").replace("2019-04-07T00:00:00.000Z", "2026-11-23T11:32:10.000Z"),
        )
        assertEquals(32.1, fix.getDouble("lat"), 1e-9)
        assertEquals(8123.4, fix.getDouble("alt_m"), 1e-9)
        assertEquals(7, fix.getInt("sats"))
        assertEquals("2026-11-23T11:32:10.000Z", fix.getString("datetime"))
        assertEquals("UTC", fix.getString("datetime_ref"))
    }

    @Test fun anImet4WithoutSatellitesSendsNoPositionButKeepsItsTimeAndName() {
        // the sample's day, for the iMet-4's time of day
        val a = SondeAdapter(imets = SondeAdapter.ImetNames()) { 1_549_778_400_000L }  // 2019-02-10 06:00 UTC
        val o = one(a, imet4NoFix)
        for (k in gpsGroup) assertFalse(k, o.has(k))
        // its GPS clock runs on, a second a frame: its time, and the name made of it, stay
        assertEquals("05:37:51Z", o.getString("datetime"))
        assertEquals("GPS", o.getString("datetime_ref"))
        assertEquals("IMET4-405.1-20190210T053613Z", o.getString("serial"))
        assertEquals(1001.85, o.getDouble("pressure_hpa"), 1e-9)
        assertEquals(26.39, o.getDouble("temp_c"), 1e-9)
        // its first frame, at 0, 0, the same sonde
        val z = one(a, imet4Zero)
        for (k in gpsGroup) assertFalse(k, z.has(k))
        assertEquals("IMET4-405.1-20190210T053613Z", z.getString("serial"))
        // once it has satellites, its position is sent
        val fix = one(a, imet4NoFix.replace("\"sats\": 0", "\"sats\": 6"))
        assertEquals(-44.20313, fix.getDouble("lat"), 1e-9)
        assertEquals(10377.0, fix.getDouble("alt_m"), 1e-9)
        assertEquals(6, fix.getInt("sats"))
    }

    /** rs41mod leaves numSV out on newer RS41 firmware (a TODO): sats 0 alone is no rule for it */
    @Test fun anRs41WithSatsZeroKeepsARealFix() {
        val o = one(rs41.replace("\"sats\": 8", "\"sats\": 0"))
        assertEquals(32.66937, o.getDouble("lat"), 1e-9)
        assertEquals(28560.22311, o.getDouble("alt_m"), 1e-6)
        assertEquals(0, o.getInt("sats"))
        assertNull(SondeAdapter.noFix(JSONObject(rs41).getJSONObject("json"), 32.66937, 35.87883))
    }

    /*
     * One iMet-4, one name, for the app's run: every source's adapter shares the app's table, so a
     * reconnect to Kismet (a new adapter at every OPENREQ) or a change on the card (a new source)
     * does not make it anew. Made anew it can split: a frequency that drifted over a 50 kHz
     * boundary, or a frame whose time is a second off its count.
     */
    private fun imetFix(freq: Long, frame: Long, time: String) = kr(
        "IMET4", "imet4iq", freq,
        """{ "type": "IMET", "frame": $frame, "id": "iMet", "datetime": "$time", "lat": 31.9, "lon": 34.7, "alt": 5432, "sats": 9, "temp": -12.3, "ref_datetime": "GPS", "ref_position": "MSL" }""",
    )

    @Test fun anImet4KeepsItsNameAcrossAReconnect() {
        val table = SondeAdapter.ImetNames()
        val first = SondeAdapter(imets = table) { noon }
        val n1 = one(first, imetFix(402_040_000, 100, "11:32:10Z")).getString("serial")
        assertEquals(n1, one(first, imetFix(402_060_000, 400, "11:37:10Z")).getString("serial"))
        // the next connection's adapter, on the same table: the drifted sonde, and a frame whose
        // time is a second off its count, keep the name
        val next = SondeAdapter(imets = table) { noon }
        assertEquals(n1, one(next, imetFix(402_060_000, 400, "11:37:10Z")).getString("serial"))
        assertEquals(n1, one(next, imetFix(402_060_000, 401, "11:37:12Z")).getString("serial"))
        // with a table of its own each, the same frames give another name: why the app shares one
        val fresh = one(SondeAdapter(imets = SondeAdapter.ImetNames()) { noon }, imetFix(402_060_000, 400, "11:37:10Z")).getString("serial")
        assertTrue(fresh != n1)
        // the app's own table is one for its whole run
        assertTrue(SondeAdapter.ImetNames.app === SondeAdapter.ImetNames.app)
    }

    @Test fun linesThatAreNotKrSondes() {
        val a = SondeAdapter()
        assertTrue(a.adapt("").isEmpty())
        assertEquals(listOf(SondeAdapter.Log("sample_rate: 48000")), a.adapt("sample_rate: 48000"))
        assertTrue(a.adapt("{ broken").single() is SondeAdapter.Log)
        assertTrue(a.adapt("""{"kr":"frame","freq_hz":1}""").isEmpty())
    }
}
