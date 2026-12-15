package io.github.oshrialmog.kismetremote.rtl

import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.source.RtlSource
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class RtlModesTest {

    @Test fun thePresets() {
        assertEquals(
            listOf(
                "315 MHz", "345 MHz", "433.92 MHz", "868.3 MHz", "915 MHz", "ADS-B 1090 MHz (aircraft)",
                "UAT 978 MHz (aircraft, US only)", "Radiosondes 400-406 MHz", "VDL2 Europe 136.725-136.975 MHz",
                "VDL2 North America 136.650-136.975 MHz", "VHF ACARS Europe 131.525-131.850 MHz", "FLARM/OGN/ADS-L 916.2 MHz",
                "FLARM/OGN/ADS-L Europe 868 MHz", "HFDL 8.9 MHz (aircraft, HF)", "Iridium 1626 MHz (satellites, ACARS)",
                "Inmarsat Aero 1545 MHz (aircraft via satellite)",
            ),
            RtlPresets.ALL.map { it.label },
        )
        val uat = RtlPresets.ALL.single { it.mode == RtlMode.UAT978 }
        assertEquals("978M", uat.frequency)
        val sondes = RtlPresets.ALL.single { it.mode == RtlMode.RADIOSONDE }
        assertEquals(listOf(404_850_000L, 402_940_000L), RtlPresets.windows(sondes.frequency))
        // a decoder preset, not a frequency: the mode goes with it
        val c = RtlPresets.apply(RtlConfig(frequency = "315M", gain = "30"), sondes)
        assertEquals(RtlMode.RADIOSONDE, c.rtlMode)
        assertEquals("30", c.gain)
        assertSame(sondes, RtlPresets.of(c))
        val aero = RtlPresets.ALL.single { it.mode == RtlMode.AERO }
        assertEquals("1545.6M", aero.frequency)
        val a = RtlPresets.apply(RtlConfig(frequency = "433.92M", gain = "38"), aero)
        assertEquals(RtlMode.AERO, a.rtlMode)
        assertEquals(1_545_600_000L, RtlSource.parseHz(a.frequency))
        assertSame(aero, RtlPresets.of(a))
        assertTrue(1_545_600_000L in RtlPresets.AERO_CENTRES)
        // a centre of the user's: no chip selected; the preset's chip gives 1545.6 MHz back
        val ownAero = a.copy(frequency = "1541.4M")
        assertNull(RtlPresets.of(ownAero))
        assertSame(aero, RtlPresets.of(RtlPresets.apply(ownAero, aero)))
    }

    @Test fun hfdl() {
        val p = RtlPresets.ALL.single { it.mode == RtlMode.HFDL }
        assertEquals("8901k", p.frequency)
        assertEquals(8_901_000L, RtlPresets.hfdlCentre(p.frequency))
        assertEquals("rtladsb", RtlMode.HFDL.sourceType)
        assertEquals("hfdl", RtlMode.HFDL.jsonType)
        assertEquals(250_000, RtlMode.HFDL.sampleRate)
        assertEquals("kismet_cap_sdr_rtladsb", RtlMode.HFDL.helper)
        assertSame(RtlMode.HFDL, RtlMode.fromKey("hfdl"))
        // the preset gives the mode with its centre; a centre of the user's leaves no chip
        // selected, and the preset's chip gives its centre back
        val c = RtlPresets.apply(RtlConfig(frequency = "433.92M", gain = "30"), p)
        assertEquals(RtlMode.HFDL, c.rtlMode)
        assertEquals("8901k", c.frequency)
        assertSame(p, RtlPresets.of(c))
        assertSame(p, RtlPresets.of(c.copy(frequency = "8.901M")))
        val own = c.copy(frequency = "13295k")
        assertNull(RtlPresets.of(own))
        assertEquals("8901k", RtlPresets.apply(own, p).frequency)
        assertSame(p, RtlPresets.of(RtlPresets.apply(own, p)))
        // centres: HFDL's band and a window either side; not a typo, not rtl_433's bands
        assertEquals(13_295_000L, RtlPresets.hfdlCentre("13.295M"))
        assertNull(RtlPresets.hfdlCentre("89010k"))
        assertNull(RtlPresets.hfdlCentre("433.92M"))
        assertNull(RtlPresets.hfdlCentre("2.7M"))
        for ((_, f) in RtlPresets.HFDL_BANDS) assertTrue(f, RtlPresets.hfdlCentre(f) != null)
        assertEquals("s10-hfdl-00000001", RtlSource.sourceName(c, "s10", "00000001"))
        assertEquals("rtladsb-00000001:name=x", RtlSource.definition(RtlMode.HFDL, "00000001", "x"))
        assertEquals("8.901000MHz", RtlSource.channelName(RtlMode.HFDL, 8_901_000))
        // the same uuid as the dongle's ADS-B source: one rtladsb helper
        assertEquals(
            RtlSource.kismetUuid("RTLSDRBlog", "Blog V4", "00000001", RtlMode.ADSB.helper),
            RtlSource.kismetUuid("RTLSDRBlog", "Blog V4", "00000001", RtlMode.HFDL.helper),
        )
        // leaving HFDL and coming back: its options are its own
        val withP = c.copy(extraArgs = "-p 3")
        val rtl = withP.withMode(RtlMode.RTL433, "433.92M")
        assertEquals("-p 3", rtl.extraArgs)
        assertEquals("-p 3", RtlPresets.apply(rtl.copy(extraArgs = "-R 40"), p).extraArgs)
    }

    @Test fun theModesAsKismetSeesThem() {
        assertEquals("rtladsb", RtlMode.UAT978.sourceType)
        assertEquals("uat978", RtlMode.UAT978.jsonType)
        assertEquals(2_083_334, RtlMode.UAT978.sampleRate)
        assertEquals("rtl433", RtlMode.RADIOSONDE.sourceType)
        assertEquals("RADIOSONDE", RtlMode.RADIOSONDE.jsonType)
        assertEquals(2_400_000, RtlMode.RADIOSONDE.sampleRate)
        // Inmarsat Aero: kr-aero's records on the dongle's rtladsb source (as UAT's), JSON type satcom
        assertEquals("rtladsb", RtlMode.AERO.sourceType)
        assertEquals("satcom", RtlMode.AERO.jsonType)
        assertEquals(1_536_000, RtlMode.AERO.sampleRate)
        assertEquals(RtlMode.UAT978.helper, RtlMode.AERO.helper)
        // The same uuid as the ADS-B source of the dongle (one rtladsb helper), and as its rtl_433 source
        val uat = RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000433", RtlMode.UAT978.helper)
        assertEquals(RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000433", RtlMode.ADSB.helper), uat)
        val sonde = RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000433", RtlMode.RADIOSONDE.helper)
        assertEquals(RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000433"), sonde)
        assertNotEquals(uat, sonde)
    }

    @Test fun namesDefinitionsAndChannels() {
        val uat = RtlConfig(mode = "uat978", frequency = "978M")
        assertEquals("s10-uat-00000433", RtlSource.sourceName(uat, "s10", "00000433"))
        assertEquals("rtladsb-00000433:name=s10-uat-00000433", RtlSource.definition(RtlMode.UAT978, "00000433", "s10-uat-00000433"))
        assertEquals("978MHz", RtlSource.channelName(RtlMode.UAT978, 978_000_000))
        val sondes = RtlConfig(mode = "radiosonde", frequency = RtlPresets.SONDE_WINDOWS, name = "roof")
        assertEquals("roof", RtlSource.sourceName(sondes, "s10", "00000433"))
        assertEquals("s10-sonde-00000433", RtlSource.sourceName(sondes.copy(name = ""), "s10", "00000433"))
        assertEquals("rtl433-00000433:name=roof", RtlSource.definition(RtlMode.RADIOSONDE, "00000433", "roof"))
        assertEquals("404.850000MHz", RtlSource.channelName(RtlMode.RADIOSONDE, 404_850_000))
        val aero = RtlConfig(mode = "aero", frequency = "1545.6M")
        assertEquals("s10-aero-00000433", RtlSource.sourceName(aero, "s10", "00000433"))
        assertEquals("rtladsb-00000433:name=s10-aero-00000433", RtlSource.definition(RtlMode.AERO, "00000433", "s10-aero-00000433"))
        assertEquals("1545.600000MHz", RtlSource.channelName(RtlMode.AERO, 1_545_600_000))
        // unchanged for the existing modes
        assertEquals("1090MHz", RtlSource.channelName(RtlMode.ADSB, 1_090_000_000))
        assertEquals("433.920000MHz", RtlSource.channelName(RtlMode.RTL433, 433_920_000))
        assertEquals("s10-adsb-00000001", RtlSource.sourceName(RtlConfig(frequency = "1090M"), "s10", "00000001"))
        assertEquals("s10-rtl433-00000001", RtlSource.sourceName(RtlConfig(), "s10", "00000001"))
    }

    /** Settings stored before there were modes: 1090 MHz is ADS-B, the rest rtl_433 */
    @Test fun storedSettingsWithoutAMode() {
        assertEquals(RtlMode.ADSB, RtlConfig.fromJson(JSONObject("""{"frequency":"1090M"}""")).rtlMode)
        assertEquals(RtlMode.ADSB, RtlConfig.fromJson(JSONObject("""{"frequency":"1090000000"}""")).rtlMode)
        assertEquals(RtlMode.RTL433, RtlConfig.fromJson(JSONObject("""{"frequency":"433.92M","gain":"30"}""")).rtlMode)
        assertEquals(RtlMode.RTL433, RtlConfig.fromJson(JSONObject("{}")).rtlMode)
        assertEquals(RtlMode.RTL433, RtlConfig(mode = "no such mode").rtlMode)
        val old = RtlConfig.fromJson(JSONObject("""{"enabled":true,"frequency":"868.3M"}"""))
        assertEquals("", old.mode)
        assertEquals("", old.playback)
        assertFalse(old.rfsensor)
        assertEquals("868.3 MHz", RtlPresets.of(old)!!.label)
    }

    @Test fun roundTrip() {
        val c = RtlConfig(mode = "radiosonde", frequency = "404.5M,402.15M", gain = "49.6", extraArgs = "-p 12 --snr 8", playback = "sondes.cu8", rfsensor = true)
        assertEquals(c, RtlConfig.fromJson(JSONObject(c.toJson().toString())))
        val u = RtlConfig(mode = "uat978", frequency = "978M")
        assertEquals(u, RtlConfig.fromJson(JSONObject(u.toJson().toString())))
    }

    @Test fun presetsByMode() {
        assertEquals("ADS-B 1090 MHz (aircraft)", RtlPresets.of(RtlConfig(mode = "adsb", frequency = "1090M"))!!.label)
        assertEquals("UAT 978 MHz (aircraft, US only)", RtlPresets.of(RtlConfig(mode = "uat978", frequency = "978M"))!!.label)
        // Windows of the user's own are still the radiosonde preset
        assertEquals("Radiosondes 400-406 MHz", RtlPresets.of(RtlConfig(mode = "radiosonde", frequency = "405.3M"))!!.label)
        // rtl_433 on 978 MHz is a custom frequency, not UAT
        assertNull(RtlPresets.of(RtlConfig(mode = "rtl433", frequency = "978M")))
        assertNull(RtlPresets.of(RtlConfig(frequency = "303.875M")))
        assertEquals(RtlMode.ADSB, RtlMode.forFrequency(1_090_000_000))
        assertEquals(RtlMode.RTL433, RtlMode.forFrequency(978_000_000))
        assertEquals(RtlMode.RTL433, RtlMode.forFrequency(null))
    }

    /**
     * Each mode keeps its own extra options: rtl_433's -R 40 or -Y autolevel would make kr-sonde
     * exit (an option it does not know), kr-sonde's --snr 8 rtl_433, every 3 s.
     */
    @Test fun eachModeKeepsItsOwnOptions() {
        val sondes = RtlPresets.ALL.single { it.mode == RtlMode.RADIOSONDE }
        val uat = RtlPresets.ALL.single { it.mode == RtlMode.UAT978 }
        val f433 = RtlPresets.ALL.single { it.label == "433.92 MHz" }
        val rtl = RtlConfig(frequency = "433.92M", extraArgs = "-p 12 -R 40 -Y autolevel")
        // to radiosondes: none of rtl_433's options, but the dongle's frequency correction
        val s = RtlPresets.apply(rtl, sondes)
        assertEquals(RtlMode.RADIOSONDE, s.rtlMode)
        assertEquals("-p 12", s.extraArgs)
        assertEquals(listOf("-p", "12"), RtlSource.splitArgs(s.extraArgs))
        assertTrue(RtlSource.sondeOptions(RtlSource.splitArgs(s.extraArgs)).isEmpty())
        // kr-sonde's own, then back to rtl_433: its options as they were
        val s2 = s.copy(extraArgs = "-p 12 --snr 8")
        val back = RtlPresets.apply(s2, f433)
        assertEquals(RtlMode.RTL433, back.rtlMode)
        assertEquals("-p 12 -R 40 -Y autolevel", back.extraArgs)
        // and to radiosondes again: kr-sonde's
        assertEquals("-p 12 --snr 8", RtlPresets.apply(back, sondes).extraArgs)
        // a custom frequency is rtl_433's: the same
        assertEquals("-p 12 -R 40 -Y autolevel", s2.withMode(RtlMode.forFrequency(303_875_000), "303.875M").extraArgs)
        // another rtl_433 preset keeps the options; a mode with none and no -p gets none
        assertEquals("-p 12 -R 40 -Y autolevel", RtlPresets.apply(rtl, RtlPresets.ALL.single { it.label == "315 MHz" }).extraArgs)
        assertEquals("", RtlPresets.apply(RtlConfig(frequency = "433.92M", extraArgs = "-R 40"), uat).extraArgs)
        // stored, and read back
        assertEquals(back, RtlConfig.fromJson(JSONObject(back.toJson().toString())))
        assertEquals(mapOf("radiosonde" to "-p 12 --snr 8"), back.modeArgs)
    }

    /**
     * The preset's two windows, +-0.95 MHz each as kr-sonde searches them (--usable), cover the
     * 401.99-405.80 MHz sondes are heard on locally (plan 1.8(b)): Bet Dagan's 405.3, Cyprus's
     * 403.0 and the iMet-4s anywhere in it, but for the 10 kHz between the windows, and neither
     * centre (whose +-1.8 kHz is not searched) on a sonde's frequency.
     */
    @Test fun thePresetsWindowsCoverTheLocalBand() {
        val usable = 950_000L
        val windows = RtlPresets.windows(RtlPresets.SONDE_WINDOWS)!!
        fun covered(hz: Long) = windows.any { Math.abs(hz - it) in 1_800L..usable }
        for (khz in 401_990L..405_800L) {
            val hz = khz * 1000
            if (hz in 403_890_001L..403_899_999L) continue  // between the windows
            if (Math.abs(hz - 403_200_000L) < 10_000) continue  // the RTL's spur, never scanned
            if (windows.any { Math.abs(hz - it) < 1_800 }) continue  // a centre, which no sonde is on (below)
            assertTrue("${khz} kHz is in no window", covered(hz))
        }
        for (sonde in listOf(405_300_000L, 403_000_000L, 404_000_000L, 405_000_000L, 401_994_000L, 402_100_000L, 405_800_000L)) {
            assertTrue("$sonde", covered(sonde))
            assertTrue("a centre on $sonde", windows.none { Math.abs(it - sonde) < 10_000 })
        }
        // what the old windows (404.5M, 402.15M) left out: 403.10-403.55 and 405.45-405.80 MHz
        for (hz in listOf(403_300_000L, 403_500_000L, 405_600_000L)) assertTrue("$hz", covered(hz))
    }

    /**
     * A dongle's own radiosonde windows come back with it: the docs' two dongles, one window
     * each, keep their split when one is moved to rtl_433 and back for a launch. The windows are
     * the frequency field, which the preset sets, so they are kept as the options are.
     */
    @Test fun theWindowsOfADongleComeBackWithIt() {
        val sondes = RtlPresets.ALL.single { it.mode == RtlMode.RADIOSONDE }
        val f433 = RtlPresets.ALL.single { it.label == "433.92 MHz" }
        val adsb = RtlPresets.ALL.single { it.mode == RtlMode.ADSB }
        val one = RtlPresets.apply(RtlConfig(frequency = "433.92M"), sondes).copy(frequency = "402.94M", extraArgs = "-p 12 --snr 8")
        assertEquals(listOf(402_940_000L), RtlPresets.windows(one.frequency))
        val away = RtlPresets.apply(one, f433)
        assertEquals("433.92M", away.frequency)
        assertEquals("402.94M", away.sondeWindows)
        // stored and read back while away, and through another mode
        val stored = RtlConfig.fromJson(JSONObject(away.toJson().toString()))
        assertEquals(away, stored)
        val further = RtlPresets.apply(stored, adsb)
        val back = RtlPresets.apply(further, sondes)
        assertEquals(RtlMode.RADIOSONDE, back.rtlMode)
        assertEquals("402.94M", back.frequency)
        assertEquals("-p 12 --snr 8", back.extraArgs)
        assertEquals("", back.sondeWindows)
        // a custom rtl_433 frequency on the way keeps them too
        val custom = one.withMode(RtlMode.forFrequency(303_875_000), "303.875M")
        assertEquals("402.94M", RtlPresets.apply(custom, sondes).frequency)
        // a dongle that never had windows of its own gets the preset's
        assertEquals(RtlPresets.SONDE_WINDOWS, RtlPresets.apply(RtlConfig(frequency = "433.92M"), sondes).frequency)
        assertEquals(RtlPresets.SONDE_WINDOWS, RtlPresets.apply(RtlConfig(frequency = "433.92M", sondeWindows = "4404.85M"), sondes).frequency)
    }

    /**
     * A window's centre must be in the radiosonde band (400.15-406 MHz) give or take 5 MHz: a
     * typo such as 4404.85M for 404.85M is named on the card, where librtlsdr's uint32_t would
     * have tuned the dongle to 109.88 MHz without a word.
     */
    @Test fun windowsOutsideTheBandAreRefused() {
        for (w in listOf("4404.85M", "4404.85M,402.94M", "109.88M", "1680M", "394.9M", "411.1M", "4699M", "5G")) {
            assertNull(w, RtlPresets.windows(w))
        }
        assertEquals(listOf(395_000_000L, 411_000_000L), RtlPresets.windows("395M,411M"))
        assertTrue(404_850_000L in RtlPresets.SONDE_CENTRES && 402_940_000L in RtlPresets.SONDE_CENTRES)
    }

    @Test fun radiosondeWindows() {
        assertEquals(listOf(404_500_000L, 402_150_000L), RtlPresets.windows("404.5M, 402.15M"))
        assertEquals(listOf(405_300_000L), RtlPresets.windows("405300000"))
        assertNull(RtlPresets.windows(""))
        assertNull(RtlPresets.windows("404.5M,abc"))
        assertNull(RtlPresets.windows((1..9).joinToString(",") { "40$it.1M" }))
        assertTrue(RtlPresets.windows((1..8).joinToString(",") { "40${it % 6}.1M" }) != null)
        assertEquals("404.500", RtlPresets.mhz(404_500_000))
    }

    @Test fun theFlarmBand() {
        assertEquals("rtladsb", RtlMode.FLARM.sourceType)
        assertEquals("kismet_cap_sdr_rtladsb", RtlMode.FLARM.helper)
        assertEquals(2_000_000, RtlMode.FLARM.sampleRate)
        assertTrue(RtlMode.FLARM.inProcess && RtlMode.ADSB.inProcess && RtlMode.UAT978.inProcess)
        assertFalse(RtlMode.RTL433.inProcess || RtlMode.RADIOSONDE.inProcess)
        val (f916, eu) = RtlPresets.ALL.filter { it.mode == RtlMode.FLARM }
        assertEquals(listOf(916_200_000L), RtlPresets.flarmChannels(f916.frequency))
        assertEquals(listOf(868_200_000L, 868_400_000L, 869_525_000L), RtlPresets.flarmChannels(eu.frequency))
        // the tunings the decoder's tests were recorded at
        assertEquals(916_600_000L, RtlPresets.flarmCentre(RtlPresets.flarmChannels(f916.frequency)!!))
        assertEquals(868_862_500L, RtlPresets.flarmCentre(RtlPresets.flarmChannels(eu.frequency)!!))
        for (ch in listOf(listOf(868_200_000L, 868_400_000L), listOf(869_525_000L), listOf(916_200_000L, 916_400_000L, 917_000_000L))) {
            val c = RtlPresets.flarmCentre(ch)!!
            assertTrue(ch.all { kotlin.math.abs(it - c) in 250_000L..800_000L })
        }
        // channels the decoder cannot take: outside the bands, not whole kHz, too many, too far
        // apart, twice, or bands mixed
        for (bad in listOf("433.92M", "868.2005M", "868.1M,868.2M,868.3M,868.4M,868.5M", "868.2M,869.9M", "868.2M,868.2M",
                "868.2M,916.2M", "", "junk", "868.2M,868.25M", "868.2M,868.399M")) {
            assertNull(bad, RtlPresets.flarmChannels(bad))
        }
        // channels 200 kHz apart are the closest the decoder takes (a packet is heard 60 kHz off)
        assertEquals(listOf(868_200_000L, 868_400_000L), RtlPresets.flarmChannels("868.4M,868.2M"))
        // two presets of one mode: each is told apart by its channels
        val on916 = RtlPresets.apply(RtlConfig(frequency = "433.92M"), f916)
        assertEquals(RtlMode.FLARM, on916.rtlMode)
        assertSame(f916, RtlPresets.of(on916))
        val onEu = RtlPresets.apply(on916, eu)
        assertSame(eu, RtlPresets.of(onEu))
        assertEquals(RtlPresets.FLARM_EUROPE, onEu.frequency)
        // the same channels written otherwise are still the preset
        assertSame(eu, RtlPresets.of(onEu.copy(frequency = "869525k,868.4M,868200000")))
        // channels of the card's own, or none it takes: no preset (the card's Custom)
        assertNull(RtlPresets.of(onEu.copy(frequency = "868.2M,868.4M")))
        assertNull(RtlPresets.of(onEu.copy(frequency = "junk")))
        // Kismet's names
        assertEquals("rtladsb-00000001:name=s10-flarm-00000001", RtlSource.definition(RtlMode.FLARM, "00000001", "s10-flarm-00000001"))
        assertEquals("s10-flarm-00000001", RtlSource.sourceName(onEu, "s10", "00000001"))
        assertEquals("868.200000MHz", RtlSource.channelName(RtlMode.FLARM, 868_200_000))
        // the same uuid as the dongle's ADS-B and UAT sources (one rtladsb helper)
        assertEquals(
            RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000001", RtlMode.ADSB.helper),
            RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000001", RtlMode.FLARM.helper),
        )
    }
}
