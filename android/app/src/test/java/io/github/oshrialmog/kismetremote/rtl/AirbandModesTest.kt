package io.github.oshrialmog.kismetremote.rtl

import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.source.RtlSource
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

/** The VDL2 and ACARS modes: their presets, channels, the dongle's centre and the decoders' command lines. */
class AirbandModesTest {

    @Test fun theModesAsKismetSeesThem() {
        assertEquals("rtladsb", RtlMode.VDL2.sourceType)
        assertEquals("vdl2", RtlMode.VDL2.jsonType)
        assertEquals(1_050_000, RtlMode.VDL2.sampleRate)  // dumpvdl2's 105 kS/s, oversampled 10 times
        assertEquals("rtladsb", RtlMode.ACARS.sourceType)
        assertEquals("acars", RtlMode.ACARS.jsonType)
        assertEquals(960_000, RtlMode.ACARS.sampleRate)  // acarsdec's 12 kS/s, 80 times
        assertTrue(RtlMode.VDL2.airband && RtlMode.ACARS.airband)
        assertFalse(RtlMode.ADSB.airband || RtlMode.UAT978.airband || RtlMode.RADIOSONDE.airband || RtlMode.RTL433.airband)
        // the dongle's rtladsb uuid, as for its ADS-B and UAT sources
        assertEquals(
            RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000001", RtlMode.ADSB.helper),
            RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000001", RtlMode.VDL2.helper),
        )
        assertEquals("s10-vdl2-00000001", RtlSource.sourceName(RtlConfig(mode = "vdl2", frequency = RtlPresets.VDL2_EUROPE), "s10", "00000001"))
        assertEquals("rtladsb-00000001:name=s10-acars-00000001", RtlSource.definition(RtlMode.ACARS, "00000001", "s10-acars-00000001"))
        assertEquals("136.850000MHz", RtlSource.channelName(RtlMode.VDL2, 136_850_000))
    }

    @Test fun thePresetsAndTheirCentres() {
        val eu = RtlPresets.ALL.single { it.label.startsWith("VDL2 Europe") }
        val na = RtlPresets.ALL.single { it.label.startsWith("VDL2 North America") }
        val acars = RtlPresets.ALL.single { it.mode == RtlMode.ACARS }
        assertEquals(listOf(136_725_000L, 136_775_000L, 136_825_000L, 136_875_000L, 136_975_000L), RtlPresets.channels(RtlMode.VDL2, eu.frequency))
        assertEquals(136_850_000L, RtlPresets.centre(RtlMode.VDL2, RtlPresets.channels(RtlMode.VDL2, eu.frequency)!!))
        // the middle (136.8125) is 12.5 kHz from 136.800: the centre moves off its DC spike
        assertEquals(136_820_000L, RtlPresets.centre(RtlMode.VDL2, RtlPresets.channels(RtlMode.VDL2, na.frequency)!!))
        assertEquals(131_687_500L, RtlPresets.centre(RtlMode.ACARS, RtlPresets.channels(RtlMode.ACARS, acars.frequency)!!))
        // each preset's channels within the decoder's reach and off the DC spike
        for (p in listOf(eu, na, acars)) {
            val ch = RtlPresets.channels(p.mode, p.frequency)!!
            val c = RtlPresets.centre(p.mode, ch)!!
            for (f in ch) assertTrue("${p.label} $f", Math.abs(f - c) in RtlPresets.DC_GUARD..RtlPresets.reach(p.mode))
        }
        // a preset gives the mode, the channels and the rest of the card kept
        val c = RtlPresets.apply(RtlConfig(frequency = "433.92M", gain = "30"), na)
        assertEquals(RtlMode.VDL2, c.rtlMode)
        assertEquals("30", c.gain)
        assertSame(na, RtlPresets.of(c))
        // channels of the card's own are no preset's, in whatever order the preset's are typed
        assertNull(RtlPresets.of(c.copy(frequency = "136.975M")))
        assertSame(eu, RtlPresets.of(c.copy(frequency = "136.975M,136.875M,136.825M,136.775M,136.725M")))
        // and a preset tapped from them gives its channels back
        assertSame(eu, RtlPresets.of(RtlPresets.apply(c.copy(frequency = "136.975M"), eu)))
        val r = RtlConfig(mode = "acars", frequency = RtlPresets.ACARS_EUROPE, extraArgs = "-p 3 -T")
        assertEquals(r, RtlConfig.fromJson(JSONObject(r.toJson().toString())))
    }

    @Test fun channelsTheCardRefuses() {
        val m = RtlMode.VDL2
        assertEquals(listOf(136_725_000L, 136_975_000L), RtlPresets.channels(m, "136.975M, 136.725M"))
        assertNull(RtlPresets.channels(m, ""))
        assertNull(RtlPresets.channels(m, "136.975M,136.975M"))  // twice
        assertNull(RtlPresets.channels(m, "136.9751M"))  // off the 5 kHz grid
        assertNull(RtlPresets.channels(m, "1369.75M"))  // a typo outside 118-137 MHz
        assertNull(RtlPresets.channels(m, "137.1M"))
        assertNull(RtlPresets.channels(m, "117.995M"))
        assertNull(RtlPresets.channels(m, "136.975M,abc"))
        assertNull(RtlPresets.channels(m, (0..8).joinToString(",") { "136.${600 + 25 * it}M" }))  // 9 channels
        assertTrue(RtlPresets.channels(m, (0..7).joinToString(",") { "136.${600 + 25 * it}M" }) != null)
        // wider than one dongle holds: VDL2 1.05 MS/s reaches 504 kHz a side, ACARS 960 kS/s 456 kHz
        assertTrue(RtlPresets.channels(m, "136.0M,136.975M") != null)
        assertNull(RtlPresets.channels(m, "135.9M,136.975M"))
        assertTrue(RtlPresets.channels(RtlMode.ACARS, "129.125M,130.025M") != null)
        assertNull(RtlPresets.channels(RtlMode.ACARS, "129.125M,130.1M"))
        // a mode that has no channels
        assertNull(RtlPresets.channels(RtlMode.RTL433, "136.975M"))
        // one channel: the dongle 20 kHz beside it, never on it
        assertEquals(136_955_000L, RtlPresets.centre(m, listOf(136_975_000L)))
    }

    @Test fun theDecodersCommandLines() {
        val eu = RtlPresets.channels(RtlMode.VDL2, RtlPresets.VDL2_EUROPE)!!
        assertEquals(
            listOf(
                "/lib/libdumpvdl2.so", "--iq-file", "-", "--sample-format", "U8", "--oversample", "10", "--centerfreq", "136850000",
                "--output", "decoded:json:file:path=-", "136725000", "136775000", "136825000", "136875000", "136975000",
            ),
            RtlSource.airbandCommand(RtlMode.VDL2, "/lib/libdumpvdl2.so", 136_850_000, eu),
        )
        val ac = RtlPresets.channels(RtlMode.ACARS, RtlPresets.ACARS_EUROPE)!!
        assertEquals(
            listOf(
                "/lib/libacarsdec.so", "-T", "--output", "json:file:path=-", "--iqfile", "file=/proc/self/fd/0,sr=960000,format=U8",
                "-c", "131.687500", "131.525000", "131.550000", "131.725000", "131.825000", "131.850000",
            ),
            RtlSource.airbandCommand(RtlMode.ACARS, "/lib/libacarsdec.so", 131_687_500, ac),
        )
        assertEquals("libdumpvdl2.so", RtlSource.airbandProgram(RtlMode.VDL2))
        assertEquals("libacarsdec.so", RtlSource.airbandProgram(RtlMode.ACARS))
        // -p, -g and -T are the dongle's; anything else is named as not used
        val o = RtlSource.dongleOptions(RtlSource.splitArgs("-p 12 -g 40 -T --raw"), sonde = false)
        assertEquals(12, o.ppm)
        assertNull(o.problem)
        assertEquals(listOf("-T", "--raw"), o.unused)
    }

    @Test fun aDecoderThatKeepsEndingAtOnceStopsTheSource() {
        val q = RtlSource.QuickExits()
        // four quick ends: started again each time; a long run in between starts the count again
        repeat(4) { assertFalse(q.ended(500)) }
        assertFalse(q.ended(RtlSource.QuickExits.QUICK_MS + 1))
        assertEquals(0, q.inARow)
        repeat(RtlSource.QuickExits.LIMIT - 1) { assertFalse(q.ended(100)) }
        // the fifth in a row: the source fails, with the last reason
        assertTrue(q.ended(100))
        assertEquals(RtlSource.QuickExits.LIMIT, q.inARow)
        q.reset()
        assertEquals(0, q.inARow)
    }

    /**
     * What the watchdog does about an end, the same for dumpvdl2, acarsdec, dumphfdl,
     * iridium-sniffer and kr-aero: options it refuses fail the source at once; a debug playback's
     * end is the recording's, never counted; else the fifth quick end in a row fails it.
     */
    @Test fun everyDecodersEndIsActedOnAlike() {
        val q = RtlSource.QuickExits()
        assertEquals(RtlSource.EndAction.FAIL, RtlSource.endAction(fatal = true, playback = false, ranMs = 60_000, quick = q))
        assertEquals(RtlSource.EndAction.FAIL, RtlSource.endAction(fatal = true, playback = true, ranMs = 100, quick = q))
        // a playback that ends at once again and again is played again, and never fails the source
        repeat(2 * RtlSource.QuickExits.LIMIT) {
            assertEquals(RtlSource.EndAction.PLAYBACK, RtlSource.endAction(fatal = false, playback = true, ranMs = 100, quick = q))
        }
        assertEquals(0, q.inARow)
        // a crash at every start (a signal: not fatal by its status)
        repeat(RtlSource.QuickExits.LIMIT - 1) {
            assertEquals(RtlSource.EndAction.RESTART, RtlSource.endAction(fatal = false, playback = false, ranMs = 100, quick = q))
        }
        assertEquals(RtlSource.EndAction.QUICK_FAIL, RtlSource.endAction(fatal = false, playback = false, ranMs = 100, quick = q))
        // one that ran a while (Android's process killer, say) is started again, and the count starts afresh
        q.reset()
        repeat(3) { RtlSource.endAction(fatal = false, playback = false, ranMs = 100, quick = q) }
        assertEquals(RtlSource.EndAction.RESTART, RtlSource.endAction(fatal = false, playback = false, ranMs = 600_000, quick = q))
        assertEquals(0, q.inARow)
    }
}
