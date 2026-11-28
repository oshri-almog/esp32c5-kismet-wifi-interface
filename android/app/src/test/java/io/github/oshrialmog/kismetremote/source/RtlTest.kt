package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.rtl.RtlMode
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class RtlTest {

    /** What the card says of samples a decoder program lost: only real losses, from 0.1 % */
    @Test fun aDecoderThatFallsBehindIsSaidTo() {
        assertNull(RtlSource.dropWarning(9_600_000, 0))
        assertNull(RtlSource.dropWarning(0, 0))
        assertNull(RtlSource.dropWarning(9_600_000, 4_000))
        assertEquals(
            "kr-sonde falls behind: 12.5% of the samples dropped; fewer channels at once (--max-channels 2) or a faster phone",
            RtlSource.dropWarning(9_600_000, 1_200_000),
        )
    }

    @Test fun krSondesOptionsAreAllButTheDongles() {
        assertEquals(
            listOf("--snr", "8", "--max-channels", "2"),
            RtlSource.sondeOptions(RtlSource.splitArgs("-p 12 --snr 8 -T -g 40 --max-channels 2")),
        )
        // --nodrop is for recordings read on a PC: in the app the samples come at the dongle's
        // pace, and kr-sonde waiting on a decoder would only make the I/Q ring overflow
        assertEquals(listOf("--snr", "8"), RtlSource.sondeOptions(RtlSource.splitArgs("--nodrop --snr 8")))
    }

    /**
     * -p and -g as the app's own decoders (radiosondes, UAT, ADS-B) read them: the last of each; a
     * -p that is not whole ppm, a -g that is neither dB nor auto, or one with no value, refused
     * (not a silent 0 ppm, or an automatic gain while the card says "gain abc")
     */
    @Test fun theDonglesOptionsAreReadOrRefused() {
        fun o(text: String, sonde: Boolean = true) = RtlSource.dongleOptions(RtlSource.splitArgs(text), sonde)
        assertEquals(12, o("-p 12 --snr 8").ppm)
        assertNull(o("-p 12 --snr 8").problem)
        assertEquals(-7, o("-p 3 -p -7").ppm)  // the last wins, as rtl_433 reads it
        assertEquals(0, o("--snr 8").ppm)
        assertNull(o("-g 40 -g auto -g 0 -g 49.6").problem)
        val half = o("-p 12.5 --snr 8")
        assertEquals("-p 12.5 in the extra options: the frequency correction is a whole number of ppm (-p 12)", half.problem)
        assertEquals("-p x in the extra options: the frequency correction is a whole number of ppm (-p 12)", o("-p x", sonde = false).problem)
        assertEquals("-g abc in the extra options: the gain is a number of dB (-g 40), or auto", o("-g abc").problem)
        assertEquals("-g NaN in the extra options: the gain is a number of dB (-g 40), or auto", o("-g NaN", sonde = false).problem)
        assertEquals("-g -5 in the extra options: the gain is a number of dB (-g 40), or auto", o("-g -5").problem)
        assertEquals("-p in the extra options has no value", o("--snr 8 -p").problem)
        // radiosondes: the rest is kr-sonde's (it checks them); UAT and ADS-B take no others
        assertEquals(emptyList<String>(), o("-p 12 -T --snr 8").unused)
        assertEquals(listOf("-T", "-p12", "--snr", "8"), o("-p 12 -T -p12 -g 40 --snr 8", sonde = false).unused)
        assertEquals(12, o("-p 12 -T -p12 -g 40 --snr 8", sonde = false).ppm)
        // what RtlConfig.ppmOption carries from rtl_433 to a mode of the app's own is read the same
        val carried = RtlConfig.ppmOption("-p 12.5 -X foo")!!
        assertEquals("-p 12.5 in the extra options: the frequency correction is a whole number of ppm (-p 12)", o(carried).problem)
    }

    /**
     * A UAT record UatAdapter refuses is on the card's warning line, with the count, and told to
     * the log and Kismet once a minute at most, as a radiosonde Problem is
     */
    @Test fun refusedUatRecordsAreOnTheCardAndToldToKismet() {
        val card = RtlSource.SondeCard()
        val r = RtlSource.Refusals(card)
        val t0 = 1_000_000L
        assertEquals("1 UAT record not sent (outside the uat978 contract): no address", r.refuse("no address", t0))
        assertEquals("1 UAT record not sent (outside the uat978 contract): no address", RtlSource.cardWarning(null, card.error(t0 + 1_000), null, null, false))
        assertNull(r.refuse("lat out of range", t0 + 30_000))  // within the minute: the card only
        assertEquals("2 UAT records not sent (outside the uat978 contract): lat out of range", card.error(t0 + 30_000))
        assertEquals("3 UAT records not sent (outside the uat978 contract): no address", r.refuse("no address", t0 + 61_000))
        assertEquals(3L, r.count)
        assertNull(card.error(t0 + 61_000 + 60_000))  // gone from the card once it is old
    }

    /**
     * kr-sonde's options the app sets itself are not passed on from the card: kr-sonde takes the
     * last of each, so a --center there would tell it a window the dongle is not on (every
     * frequency, and every iMet-4 name, wrong), and a --rate would decode nothing
     */
    @Test fun theAppsOwnKrSondeOptionsAreNotTakenFromTheCard() {
        val card = RtlSource.splitArgs("-p 12 --center 402940000 --snr 8 --rate 1200000 --windows 404850000 --bin /tmp --never 404.1M")
        val own = RtlSource.sondeOptions(card)
        assertEquals(listOf("--snr", "8", "--never", "404.1M"), own)
        assertEquals(listOf("--center", "402940000", "--rate", "1200000", "--windows", "404850000", "--bin", "/tmp"), RtlSource.appOwnedSondeOptions(card))
        // the command kr-sonde gets: one of each, the app's
        val cmd = SondeRunner.command("/lib/libkrsonde.so", "/lib", 2_400_000, listOf(404_850_000, 402_940_000), 404_850_000, own)
        for (o in RtlSource.APP_OWNED_SONDE_OPTIONS) assertEquals(o, 1, cmd.count { it == o })
        assertEquals("404850000", cmd[cmd.indexOf("--center") + 1])
        assertEquals("2400000", cmd[cmd.indexOf("--rate") + 1])
        assertEquals(emptyList<String>(), RtlSource.appOwnedSondeOptions(RtlSource.splitArgs("--snr 8 -T")))
    }

    /**
     * A recording that cannot be played back is refused with why: one shorter than a dongle
     * buffer too, which would be read again for every few bytes, on a core of its own
     */
    @Test fun aRecordingWithoutSamplesIsRefused() {
        val dir = java.nio.file.Files.createTempDirectory("kr-playback").toFile()
        try {
            val f = java.io.File(dir, "r.cu8")
            assertEquals("the recording $f is not there", RtlSource.playbackProblem(f))
            for (n in listOf(0, 1, 3, FilePump.MIN_RECORDING - 2)) {
                f.writeBytes(ByteArray(n))
                assertEquals("the recording $f holds too few samples to play back ($n bytes; it needs 131072)", RtlSource.playbackProblem(f))
            }
            f.writeBytes(ByteArray(FilePump.MIN_RECORDING))
            assertNull(RtlSource.playbackProblem(f))
        } finally {
            dir.deleteRecursively()
        }
    }

    /** A playback that stops as it runs says why, for the source's failure, instead of a card at 0 kS/s */
    @Test fun aPlaybackThatStoppedSaysWhy() {
        val dir = java.nio.file.Files.createTempDirectory("kr-playback").toFile()
        try {
            val f = java.io.File(dir, "r.cu8").apply { writeBytes(ByteArray(FilePump.MIN_RECORDING)) }
            assertNull(RtlSource.playbackStopped(f, null, 0))
            // the native writer's error (radiosondes): the recording still there, but unreadable
            assertEquals("the playback of r.cu8 stopped: it could not be read (error 5)", RtlSource.playbackStopped(f, null, -5))
            // the in-process playback's (ADS-B, UAT)
            assertEquals("the playback of r.cu8 stopped: Input/output error", RtlSource.playbackStopped(f, "Input/output error", 0))
            // what is wrong with the recording now, first
            f.writeBytes(ByteArray(3))
            assertEquals("the playback of r.cu8 stopped: the recording $f holds too few samples to play back (3 bytes; it needs 131072)", RtlSource.playbackStopped(f, null, -5))
            f.delete()
            assertEquals("the playback of r.cu8 stopped: the recording $f is not there", RtlSource.playbackStopped(f, "x", 0))
        } finally {
            dir.deleteRecursively()
        }
    }

    /**
     * An rtl_433 playback (debug) whose recording is removed, cut short or cannot be opened ends
     * the source with why, rather than an rtl_433 started again every 3 s with nothing said: rtl_433
     * logs "Opening file ... failed!" for a file it cannot read, and still exits 0.
     */
    @Test fun anRtl433PlaybackThatStoppedSaysWhy() {
        val dir = java.nio.file.Files.createTempDirectory("kr-playback").toFile()
        try {
            val f = java.io.File(dir, "r.cu8").apply { writeBytes(ByteArray(FilePump.MIN_RECORDING)) }
            val ended = listOf("Input: Test mode active. Reading samples from file: $f", "Input: Test mode file issued 16 packets")
            assertNull(RtlSource.rtl433PlaybackStopped(f, ended))  // the end of the recording: it plays again
            val unreadable = listOf("Input: Opening file \"$f\" failed!")
            assertEquals("the playback of r.cu8 stopped: rtl_433 could not read it (Input: Opening file \"$f\" failed!)", RtlSource.rtl433PlaybackStopped(f, unreadable))
            f.writeBytes(ByteArray(3))
            assertEquals("the playback of r.cu8 stopped: the recording $f holds too few samples to play back (3 bytes; it needs 131072)", RtlSource.rtl433PlaybackStopped(f, ended))
            f.writeBytes(ByteArray(FilePump.MIN_RECORDING))
            // a format rtl_433 reads from the name and cannot take (433_am.cu8: AM and CU8), and still exits 0
            val badFormat = listOf("Input: Test mode active. Reading samples from file: $f", "Input: Input format invalid \"AM CU8\"")
            assertEquals("the playback of r.cu8 stopped: rtl_433 cannot read its format, as its name gives it (Input: Input format invalid \"AM CU8\")",
                RtlSource.rtl433PlaybackStopped(f, badFormat))
            // an option rtl_433 refuses, or -R 999: exit 1, which a restart does not cure
            val badOption = listOf("rtl_433: Unknown option -- 'Z'", "Use -h for usage help and see https://triq.org/ for documentation.")
            assertEquals("the playback of r.cu8 stopped: rtl_433 exited with status 1 (${badOption.joinToString(" | ")})",
                RtlSource.rtl433PlaybackStopped(f, badOption, 1))
            assertEquals("the playback of r.cu8 stopped: rtl_433 exited with status 1", RtlSource.rtl433PlaybackStopped(f, emptyList(), 1))
            // the end of the recording (0), or rtl_433 killed (a signal): it plays again
            assertNull(RtlSource.rtl433PlaybackStopped(f, ended, 0))
            assertNull(RtlSource.rtl433PlaybackStopped(f, ended, 137))
            f.delete()
            assertEquals("the playback of r.cu8 stopped: the recording $f is not there", RtlSource.rtl433PlaybackStopped(f, ended + unreadable))
        } finally {
            dir.deleteRecursively()
        }
    }

    /**
     * kr-sonde's error (a decoder it cannot start) stays on the card's warning line, though its
     * scan line, a fraction of a millisecond later, replaces the status: the lines are kr-sonde's
     * own, from the native test's dft_detect that exec refuses (work/noexec.kr).
     */
    @Test fun aKrSondeErrorStaysOnTheCard() {
        val lines = listOf(
            "{\"kr\":\"start\",\"rate\":2400000,\"window_hz\":404500000,\"windows\":[404500000],\"usable_hz\":950000,\"never\":[403200000],\"first_frame_s\":30,\"stage_taps\":[55,67]}",
            "{\"kr\":\"error\",\"message\":\"cannot start dft_detect: Exec format error\"}",
            "{\"kr\":\"scan\",\"window_hz\":404500000,\"noise_db\":43.9,\"peaks\":[{\"freq_hz\":404600000,\"snr_db\":45.2}],\"detecting\":0,\"channels\":0,\"t\":2.00}",
        )
        val adapter = SondeAdapter()
        val card = RtlSource.SondeCard()
        card.reset("scanning 404.500 MHz")
        val t0 = 1_000_000L
        for (l in lines) for (o in adapter.adapt(l)) card.take(o, t0)
        // the card's next look, 2 s on: the scan's status, and the error on the warning line
        assertEquals("scanning 404.500 MHz, peaks 404.600 (45 dB)", card.state)
        assertEquals("kr-sonde: cannot start dft_detect: Exec format error", card.error(t0 + 2_000))
        assertEquals(
            "kr-sonde: cannot start dft_detect: Exec format error",
            RtlSource.cardWarning(null, card.error(t0 + 2_000), null, null, false),
        )
        // a minute on, without another, it is gone; a new start clears it at once
        assertNull(card.error(t0 + 61_000))
        for (o in adapter.adapt(lines[1])) card.take(o, t0 + 61_000)
        assertEquals("kr-sonde: cannot start dft_detect: Exec format error", card.error(t0 + 62_000))
        card.reset("scanning 404.850 MHz")
        assertNull(card.error(t0 + 62_000))
        assertEquals("scanning 404.850 MHz", card.state)
    }

    /**
     * A debug playback has no gain to raise or lower, and the cabled UAT test file is very quiet
     * between its bursts (RMS 2.93): no gain advice for a playback, which said "raise the gain"
     * on every update while it decoded every message.
     */
    @Test fun noGainAdviceForAPlayback() {
        val weak = RtlSource.level(1_000_000, 0, (2.93 * 2.93 * 1_000_000).toLong())!!
        assertEquals("The signal is very weak: raise the gain", RtlSource.cardWarning(null, null, null, weak, false))
        assertEquals("", RtlSource.cardWarning(null, null, null, weak, true))
        val clips = RtlSource.level(1_000_000, 98_000, 4_900_000_000)!!
        assertEquals("", RtlSource.cardWarning(null, null, null, clips, true))
        assertEquals("kr-sonde exited; kr-sonde falls behind", RtlSource.cardWarning("kr-sonde exited", null, "kr-sonde falls behind", clips, true))
    }

    /**
     * rtl_433's bias-T is rtl_tcp's 0x0e, which the app's rtl_tcp server takes only when the
     * dongle's rtl_433 options ask for it (-t biastee=1): another app on the phone reaching the
     * server cannot power the antenna port.
     */
    @Test fun theBiasTeeOnlyWhenRtl433sOptionsAskForIt() {
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-p 12 -t biastee=1")))
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t \"direct_samp=2,biastee=1\"")))
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-tbiastee")))
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-p 12 -R 40")))
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t digital_agc=1")))
        // the last -t is the one rtl_433 takes
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=1 -t digital_agc=1")))
        assertFalse(RtlSource.rtl433BiasTee(emptyList()))
        // as rtl_433 reads it: a biastee that turns it off is not one that asks for it
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=0")))
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=off")))
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=1,biastee=0")))
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=0,biastee")))
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=true")))
        assertTrue(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=1,digital_agc=1")))
        // rtl_433's value runs on to the end: "true,digital_agc=1" is not "true", and atoi gives 0
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biastee=true,digital_agc=1")))
        // the key exactly
        assertFalse(RtlSource.rtl433BiasTee(RtlSource.splitArgs("-t biasteex=1")))
    }

    /**
     * What another app did to the rtl_tcp server is said once each time it grows, and again after
     * a reconnect: each open's server counts from 0, so its first let-go or refusal is news.
     */
    @Test fun theRtlTcpServersWarningsAfterAReconnect() {
        fun st(letGo: Long, bias: Long) = LongArray(8).also { it[6] = letGo; it[7] = bias }
        val first = RtlSource.ServerWatch()
        assertEquals(1, first.news(st(1, 0)).size)
        assertEquals(0, first.news(st(1, 0)).size)
        assertEquals(2, first.news(st(2, 1)).size)
        // the source reconnects: a new RtlNative, a new watch
        val second = RtlSource.ServerWatch()
        assertEquals(listOf("let go"), second.news(st(1, 0)).map { it.substringAfterLast(": ") })
        assertEquals(listOf("refused"), second.news(st(1, 1)).map { it.substringAfterLast(": ") })
    }

    /**
     * The UAT poller sends only records the contract allows; the card's "last:" line is the last
     * one sent, not a record it kept from Kismet, and a poll that sent nothing gives none.
     */
    @Test fun theCardsLastUatDecodeIsOneKismetGot() {
        val good = """{"address":"a12345","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0}"""
        val bad = """{"address":"a66ef1","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"gs_kt":65535}"""
        assertNull(UatAdapter.problem(good))
        val refused = mutableListOf<String>()
        val sent = RtlSource.sendable(RtlMode.UAT978, listOf(good, bad)) { f, _ -> refused += f }
        assertEquals(listOf(good), sent)
        assertEquals(listOf(bad), refused)
        assertEquals(UatAdapter.summary(good), RtlSource.lastSummary(RtlMode.UAT978, sent))
        assertTrue(RtlSource.lastSummary(RtlMode.UAT978, sent)!!.contains("A12345", ignoreCase = true))
        assertNull(RtlSource.lastSummary(RtlMode.UAT978, RtlSource.sendable(RtlMode.UAT978, listOf(bad)) { _, _ -> }))
        assertEquals(listOf("*8d4b1234;"), RtlSource.sendable(RtlMode.ADSB, listOf("*8d4b1234;")) { _, _ -> error("ADS-B is not refused") })
    }

    /** A decode of the app's flex decoder, as rtl_433 printed it for the remote Mayhem shows as Princeton 42A98. */
    private val princeton = """{"time" : "@0.325876s", "model" : "Princeton", "count" : 1, "num_rows" : 1, "rows" : [{"len" : 25, "data" : "42a9880"}], "codes" : ["{25}42a9880"], "mod" : "ASK", "freq" : 434.216, "rssi" : 1.281, "snr" : 11.667, "noise" : -11.668}"""

    @Test fun princetonGetsItsAddressAsId() {
        val o = JSONObject(RtlSource.withPrincetonId(princeton))
        assertEquals("42A98", o.getString("id"))
        assertEquals(8, o.getInt("button"))
        assertEquals("Princeton", o.getString("model"))
        assertEquals(1.281, o.getDouble("rssi"), 0.0)
    }

    @Test fun theFrameIsTakenFromTheRowThatHoldsIt() {
        // A stray pulse ahead of the frame: an empty first row, the frame in the second
        val stray = princeton.replace(
            """"rows" : [{"len" : 25, "data" : "42a9880"}]""",
            """"rows" : [{"len" : 0, "data" : ""}, {"len" : 26, "data" : "2154c40"}, {"len" : 25, "data" : "42a9880"}]""",
        )
        assertEquals("42A98", JSONObject(RtlSource.withPrincetonId(stray)).getString("id"))
        // No whole frame at all: passed on without an id
        val none = princeton.replace(""""len" : 25""", """"len" : 26""")
        assertSame(none, RtlSource.withPrincetonId(none))
    }

    @Test fun pt2262RemotesAreKnownByTheirAddressTrits() {
        // PT2262: address trits 1F0F 0110 as bit pairs 11 01 00 01 00 11 11 00 = 0xD13C, then the
        // data trits of button A (11 00 00 00) and the sync bit
        fun pt(button: String) = princeton.replace("42a9880", "d13c${button}0")
        val a = JSONObject(RtlSource.withPrincetonId(pt("c0")))
        val b = JSONObject(RtlSource.withPrincetonId(pt("30")))
        assertEquals("D13C", a.getString("id"))
        assertEquals("D13C", b.getString("id"))
        assertEquals(0xC0, a.getInt("button"))
        assertEquals(0x30, b.getInt("button"))
    }

    @Test fun otherRecordsPassAsTheyAre() {
        val acurite = """{"model" : "Acurite-Rain899", "id" : 15536, "rain_mm" : 4.572}"""
        assertSame(acurite, RtlSource.withPrincetonId(acurite))
        val short = princeton.replace("\"len\" : 25", "\"len\" : 12")
        assertSame(short, RtlSource.withPrincetonId(short))
        assertSame("not json Princeton", RtlSource.withPrincetonId("not json Princeton"))
    }

    @Test fun flexDecoderSpec() {
        // The timing measured from the remote: 350/1045 us pulses, 25 bits, short pulse 0
        assertEquals("n=Princeton,m=OOK_PWM,s=350,l=1045,r=5000,g=1300,t=200,bits>=24,invert", RtlSource.PRINCETON_FLEX)
    }

    @Test fun levelAndWarnings() {
        // the dongle at 40 dB: no clipping, rms 21 (the measured values)
        val ok = RtlSource.level(1_000_000, 0, (21.0 * 21.0 * 1_000_000).toLong())!!
        assertEquals(21.0, ok.rms, 0.01)
        assertNull(ok.warning)
        // auto gain: a tenth of the bytes at the rails
        assertEquals("The signal clips: lower the gain", RtlSource.level(1_000_000, 98_000, 4_900_000_000)!!.warning)
        // 10 dB: almost nothing over the ADC's own noise
        assertEquals("The signal is very weak: raise the gain", RtlSource.level(1_000_000, 0, 1_000_000)!!.warning)
        assertNull(RtlSource.level(0, 0, 0))
    }

    @Test fun gainSetting() {
        assertEquals(40.0, RtlConfig().gainDb!!, 0.0)
        assertNull(RtlConfig(gain = "auto").gainDb)
        assertEquals(49.6, RtlConfig(gain = "49.6").gainDb!!, 0.0)
        // stored before the gain existed: 40 dB, not the tuner's automatic gain
        assertEquals("40", RtlConfig.fromJson(JSONObject("""{"enabled":true,"frequency":"433.92M"}""")).gain)
        val c = RtlConfig(frequency = "315M", gain = "30", extraArgs = "-p 12")
        assertEquals(c, RtlConfig.fromJson(JSONObject(c.toJson().toString())))
    }
}
