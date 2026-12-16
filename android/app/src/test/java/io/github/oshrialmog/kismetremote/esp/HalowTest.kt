package io.github.oshrialmog.kismetremote.esp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Wi-Fi HaLow (802.11ah / S1G): the per-region channel plans (HalowRegions, generated from the
 * Morse Micro SDK regulatory DB), the US-plan convenience helpers (Channels.halow*), and the
 * channel spec the monitor firmware reads. A channel's identity is its centre frequency; numbers
 * are unique only WITHIN a region, so Channels.isValid spans the cross-region union (the board
 * resolves a number against its active region). Also the CAPS line a board reports.
 */
class HalowTest {

    @Test fun theRadio() {
        val r = Radio.HALOW
        assertEquals("HALOW", r.modeCommand)
        assertEquals("halow", r.kismetMode)
        assertEquals(127, r.linktype)   // radiotap from the board
        assertEquals(127, r.kismetDlt)  // radiotap for Kismet
        assertEquals(5, r.uuidDigit)
        assertEquals("halow", r.nameWord)
        assertEquals(Radio.HALOW, Radio.fromKismetMode("halow"))
    }

    @Test fun theUsBandwidthHelpers() {
        // Channels.halow* describe the US (default-region) plan: 48 channels numbered 1..51, each
        // number unique across the four widths, so the number alone fixes the bandwidth there.
        assertEquals(listOf(12, 28, 44), Channels.halowChannels(8))
        assertEquals(listOf(8, 16, 24, 32, 40, 48), Channels.halowChannels(4))
        assertEquals((2..50 step 4).toList(), Channels.halowChannels(2))        // 2,6,...,50
        assertEquals((1..51 step 2).toList(), Channels.halowChannels(1))        // odd 1..51
        assertEquals(listOf(12, 28, 44), Channels.DEFAULT_HALOW_CHANNELS)
        // The four width groupings together are exactly the US region plan.
        assertEquals(
            HalowRegions.numbers(HalowRegion.US).toSortedSet(),
            (Channels.halowChannels(1) + Channels.halowChannels(2) +
                Channels.halowChannels(4) + Channels.halowChannels(8)).toSortedSet(),
        )
    }

    @Test fun usBandwidthOfAChannel() {
        assertEquals(8, Channels.halowBandwidth(12))
        assertEquals(8, Channels.halowBandwidth(28))
        assertEquals(8, Channels.halowBandwidth(44))
        assertEquals(4, Channels.halowBandwidth(8))
        assertEquals(4, Channels.halowBandwidth(48))
        assertEquals(2, Channels.halowBandwidth(2))
        assertEquals(2, Channels.halowBandwidth(26))
        assertEquals(1, Channels.halowBandwidth(1))
        assertEquals(1, Channels.halowBandwidth(51))
        // Not channels in the US plan (even but in no US width): 4, 20, 36, and out of range.
        for (ch in listOf(0, 4, 20, 36, 52, 53)) assertNull("$ch", Channels.halowBandwidth(ch))
    }

    @Test fun validitySpansTheCrossRegionUnion() {
        // isValid(HALOW) is the loosest "a HaLow channel number at all" test: valid if any region
        // uses it. 4/20/36 are not US channels but are JP/KR/AU channels, so they are valid; the
        // board accepts them against whichever region it is set to.
        assertEquals((1..51).toSet() + setOf(55, 59), HalowRegions.allNumbers)
        for (ch in HalowRegions.allNumbers) assertTrue("$ch", Channels.isValid(ch, Radio.HALOW))
        assertTrue(Channels.isValid(4, Radio.HALOW))    // JP
        assertTrue(Channels.isValid(20, Radio.HALOW))   // KR
        assertTrue(Channels.isValid(36, Radio.HALOW))   // AU/JP
        // Numbers no region uses.
        for (ch in listOf(0, 52, 53, 54, 56, 60)) assertFalse("$ch", Channels.isValid(ch, Radio.HALOW))
    }

    @Test fun kismetIsOfferedTheFullUnion() {
        // offered() lists every channel so Kismet's hop/lock UI can reach any of them; for HaLow
        // that is the union (EspSource advertises the active region's numbers itself).
        val union = (1..51).toList() + listOf(55, 59)
        assertEquals(union, Channels.all(Radio.HALOW))
        assertEquals(union, Channels.offered(Radio.HALOW, emptyList()))
        assertEquals(union.size, Channels.offered(Radio.HALOW, listOf(28)).size)
    }

    @Test fun specIsExplicitNumbersForTheFirmware() {
        // The monitor firmware's parser reads integers, not ranges, and a HaLow range would mix
        // bandwidths, so formatSpec never emits a range for HaLow.
        assertEquals("12,28,44", Channels.formatSpec(listOf(44, 12, 28), Radio.HALOW))
        assertEquals("2,6,10,14,18,22,26,30,34,38,42,46,50", Channels.formatSpec(Channels.halowChannels(2), Radio.HALOW))
        assertFalse('-' in Channels.formatSpec(Channels.all(Radio.HALOW), Radio.HALOW))
        // parseSpec round-trips an explicit list and rejects a number no region uses.
        assertEquals(listOf(12, 28, 44), Channels.parseSpec("12,28,44", Radio.HALOW))
        assertEquals(
            "52 is not a Wi-Fi HaLow (802.11ah) channel",
            runCatching { Channels.parseSpec("52", Radio.HALOW) }.exceptionOrNull()?.message,
        )
    }

    @Test fun channelFieldNotCarriedToOrFromHalow() {
        assertEquals("", Channels.keptOnRadioChange("12,28,44", Radio.HALOW, Radio.WIFI))
        assertEquals("", Channels.keptOnRadioChange("1,6,11", Radio.WIFI, Radio.HALOW))
        assertEquals("", Channels.keptOnRadioChange("28", Radio.HALOW, Radio.ITS))
    }

    @Test fun regionPlans() {
        // Each exposed region's channel count (these mirror regulatory_db_domains[] in the firmware).
        assertEquals(48, HalowRegions.channels(HalowRegion.US).size)
        assertEquals(48, HalowRegions.channels(HalowRegion.CA).size)
        assertEquals(26, HalowRegions.channels(HalowRegion.AU).size)
        assertEquals(23, HalowRegions.channels(HalowRegion.NZ).size)
        assertEquals(12, HalowRegions.channels(HalowRegion.JP).size)
        assertEquals(16, HalowRegions.channels(HalowRegion.KR).size)
        assertEquals(7, HalowRegions.channels(HalowRegion.EU).size)
        assertEquals(9, HalowRegions.channels(HalowRegion.GB).size)
        assertEquals(3, HalowRegions.channels(HalowRegion.IN).size)
        // Numbers are unique within a region (one number -> one width there).
        for (region in HalowRegion.entries.filter { it != HalowRegion.ALL }) {
            val nums = HalowRegions.numbers(region)
            assertEquals("duplicate number in $region", nums.size, nums.toSet().size)
            for (n in nums) assertEquals("width lookup $region/$n", HalowRegions.bandwidthOf(region, n), HalowRegions.channels(region).first { it.number == n }.bwMhz)
        }
        // Different regions, same number, different frequency: US ch 1 is 902.5 MHz, EU ch 1 is 863.5.
        assertEquals(902500, HalowRegions.channels(HalowRegion.US).first { it.number == 1 }.freqKhz)
        assertEquals(863500, HalowRegions.channels(HalowRegion.EU).first { it.number == 1 }.freqKhz)
    }

    @Test fun regionFrequenciesAndWidths() {
        // The ALL union is addressed by frequency, so it dedups to one entry per (freq, bw) but can
        // hold the same number at two frequencies. Every union channel belongs to some real region.
        val all = HalowRegions.channels(HalowRegion.ALL)
        assertEquals("union has a duplicate (freq,bw)", all.size, all.map { it.freqKhz to it.bwMhz }.toSet().size)
        val regionFreqBw = HalowRegion.entries.filter { it != HalowRegion.ALL }
            .flatMap { HalowRegions.channels(it) }.map { it.freqKhz to it.bwMhz }.toSet()
        assertEquals(regionFreqBw, all.map { it.freqKhz to it.bwMhz }.toSet())
        // Bandwidths a region offers.
        assertEquals(listOf(1, 2, 4, 8), HalowRegions.bandwidths(HalowRegion.US))
        assertEquals(listOf(1, 2), HalowRegions.bandwidths(HalowRegion.EU))
        assertEquals(listOf(1), HalowRegions.bandwidths(HalowRegion.IN))
    }

    @Test fun regionDefaults() {
        // Default scan set: the region's 8 MHz channels, or every channel where it has none.
        assertEquals(listOf(12, 28, 44), HalowRegions.defaultNumbers(HalowRegion.US))
        assertEquals(HalowRegions.numbers(HalowRegion.EU), HalowRegions.defaultNumbers(HalowRegion.EU))  // no 8 MHz
        assertEquals(HalowRegions.numbers(HalowRegion.IN), HalowRegions.defaultNumbers(HalowRegion.IN))
        assertTrue(HalowRegions.defaultNumbers(HalowRegion.AU).all { HalowRegions.bandwidthOf(HalowRegion.AU, it) == 8 })
        assertEquals(HalowRegion.US, HalowRegion.fromCode("us"))
        assertEquals(HalowRegion.ALL, HalowRegion.fromCode("ALL"))
        assertNull(HalowRegion.fromCode("ZZ"))
    }

    @Test fun capsFromAC5() {
        val c = BoardCaps.parse("...noise...\n<<CAPS>> v=1 chip=esp32c5 radios=wifi,ble,802154,its\nmore")
        assertEquals("esp32c5", c?.chip)
        assertEquals(setOf(Radio.WIFI, Radio.BTLE, Radio.ZIGBEE, Radio.ITS), c?.radios)
        assertNull(c?.region)
        assertEquals(emptyList<HalowRegion>(), c?.regions)
    }

    @Test fun capsFromAHalowBoard() {
        val c = BoardCaps.parse("<<CAPS>> v=1 chip=esp32s3 radios=halow region=US regions=AU,CA,EU,GB,IN,JP,KR,NZ,US,ALL\n")
        assertEquals("esp32s3", c?.chip)
        assertEquals(setOf(Radio.HALOW), c?.radios)
        assertEquals(HalowRegion.US, c?.region)
        assertEquals(10, c?.regions?.size)
        assertTrue(c?.regions?.contains(HalowRegion.ALL) == true)
        assertTrue(c?.regions?.contains(HalowRegion.US) == true)
    }

    @Test fun capsIsTolerantAndMayBeAbsent() {
        assertNull(BoardCaps.parse("no marker here"))
        assertNull(BoardCaps.parse(""))
        assertNull(BoardCaps.parse("<<CAPS>> v=1"))  // neither chip nor radios
        // Unknown keys and unknown radio tokens are ignored, not fatal.
        val c = BoardCaps.parse("<<CAPS>> v=2 chip=esp32c6 radios=wifi,quux,ble foo=bar trailing")
        assertEquals("esp32c6", c?.chip)
        assertEquals(setOf(Radio.WIFI, Radio.BTLE), c?.radios)
    }
}
