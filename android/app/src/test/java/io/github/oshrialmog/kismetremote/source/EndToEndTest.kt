package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.kismet.KismetV3
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.util.Collections

/**
 * Recordings through the app's framework to the records Kismet gets, on the PC builds of the
 * native parts (native/test/run-native-tests.sh leaves them, and the recordings, in
 * native/build/host; Gradle passes that as kr.hostdir). Skipped without them.
 *
 * - Radiosondes: 30 s of the RS repository's RS41 recording, placed in a 2.4 MS/s stream (iqmix), played
 *   twice (FileFeed, as fast as kr-sonde reads) to kr-sonde, which SondeRunner runs as the app does
 *   (the decoder-process framework), its lines through SondeAdapter into Kismet's frames: the same
 *   frames and serials as rs41mod alone on the recording. Then the same as the app's own playback
 *   plays it: through the native I/Q writer built for the PC, at the sample rate.
 * - UAT: dump978's sample data as I/Q (uat_synth), played to the app's UAT decoder code (uat.c,
 *   built as a program for the PC: uat_test, which reads it as the dongle's 256 KiB buffers come),
 *   through UatAdapter into Kismet's frames: one uat978 record a downlink message. In the app the
 *   decoder runs in its own process (JNI: FilePump, nativeUatFeed, the poller), which this does
 *   not run; native/test/run-native-tests.sh feeds uat.c the playback's 208332-byte pieces too.
 */
class EndToEndTest {
    private val host: File? = System.getProperty("kr.hostdir")?.let { File(it) }?.takeIf { File(it, "bin").isDirectory }

    /** The JSON of each JSON record Kismet would get, by its type */
    private fun kismetJson(frame: ByteArray): Pair<String, JSONObject> {
        val j = KismetV3.decode(frame)[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
        return (j[1L] as String) to JSONObject(j[4L] as String)
    }

    private fun waitFor(d: DecoderProcess, seconds: Int) {
        val until = System.currentTimeMillis() + seconds * 1000L
        while (d.alive && System.currentTimeMillis() < until) Thread.sleep(50)
    }

    @Test fun radiosondesFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val bin = File(host, "bin")
        val rec = File(host, "fixtures/sonde_rs41.cu8")
        val ref = File(host, "fixtures/sonde_rs41.ref")
        assumeTrue(rec.isFile && ref.isFile)
        val want = ref.readLines().filter { it.startsWith("{") }.map { JSONObject(it) }.map { it.getString("id") to it.getLong("frame") }.toSet()
        assertTrue(want.isNotEmpty())

        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val tunes = Collections.synchronizedList(mutableListOf<Long>())
        val adapter = SondeAdapter(rfsensor = true)
        val feed = FileFeed(rec, 4_800_000, paced = false, loops = 2)
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        // as RtlSource.openSondes runs it for a recording: one window
        val r = SondeRunner(
            "e2e", File(bin, "libkrsonde.so").path, bin.path, 2_400_000, listOf(404_500_000L), listOf("--nodrop"), feed, adapter,
        ) { out ->
            when (out) {
                is SondeAdapter.Record -> got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), out.jsonType, 1790000000, 0, out.json))
                is SondeAdapter.Tune -> tunes += out.hz
                else -> {}
            }
        }
        r.start()
        assertEquals("404500000", r.process.lastCommand.let { it[it.indexOf("--center") + 1] })
        val d = r.process
        waitFor(d, 240)
        Thread.sleep(200)
        val sondes = got.filter { it.first == "RADIOSONDE" }.map { it.second }
        val pairs = sondes.map { it.getString("serial") to it.getLong("frame") }.toSet()
        assertEquals(want, pairs)
        for (r in sondes) {
            assertEquals("RS41", r.getString("type"))
            assertEquals("rs41mod", r.getString("decoder"))
            assertTrue(Math.abs(r.getLong("freq_hz") - 404_050_000) < 5000)
            for (k in r.keys()) assertTrue(k, k in SondeAdapter.FIELDS)
        }
        // the interim RFSENSOR record, one with each
        assertEquals(sondes.size, got.count { it.first == "RTL433" })
        assertTrue(tunes.isEmpty())  // one window: nowhere else to go
        assertEquals(2 * rec.length(), feed.stats()[0])
        d.stop()
    }

    /**
     * The same recording as the app plays it on the phone (RtlSource.openSondes): through the
     * native I/Q writer (IqReader.openFile, built for the PC: native/test/jni_host.c), its pipe
     * and redirect, at the sample rate, to kr-sonde under SondeRunner. Real time: about 35 s, for
     * the recording's first frames come again on its second play. kr-sonde keeps up: nothing is
     * dropped, and its frames are rs41mod's own.
     */
    @Test fun radiosondesThroughTheAppsPlayback() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val jni = (System.getProperty("java.library.path") ?: "").split(File.pathSeparator).any { File(it, "libkrnative.so").isFile }
        assumeTrue("no PC build of the native I/Q writer", jni)
        val bin = File(host, "bin")
        val rec = File(host, "fixtures/sonde_rs41.cu8")
        val ref = File(host, "fixtures/sonde_rs41.ref")
        assumeTrue(rec.isFile && ref.isFile)
        val want = ref.readLines().filter { it.startsWith("{") }.map { JSONObject(it) }.map { it.getString("id") to it.getLong("frame") }.toSet()
        val got = Collections.synchronizedSet(mutableSetOf<Pair<String, Long>>())
        val other = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = DongleFeed(io.github.oshrialmog.kismetremote.rtl.IqReader.openFile(rec.path, 2_400_000), "the recording ${rec.name}")
        try {
            val r = SondeRunner(
                "e2e", File(bin, "libkrsonde.so").path, bin.path, 2_400_000, listOf(404_500_000L),
                RtlSource.sondeOptions(listOf("--dwell", "2", "--detect", "2", "--nodrop")), feed, SondeAdapter(),
            ) { out ->
                when (out) {
                    is SondeAdapter.Record -> {
                        val (type, j) = kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), out.jsonType, 1790000000, 0, out.json))
                        if (type == "RADIOSONDE") got += j.getString("serial") to j.getLong("frame") else other += type
                    }
                    is SondeAdapter.Tune -> other += "tune ${out.hz}"
                    else -> {}
                }
            }
            assertFalse("--nodrop never reaches kr-sonde in the app", "--nodrop" in r.command())
            r.start()
            assertFalse("the redirect works on a PC", feed.pumped)
            val until = System.currentTimeMillis() + 50_000
            while (!got.containsAll(want) && System.currentTimeMillis() < until) Thread.sleep(200)
            val st = feed.stats()
            r.stop()
            assertEquals(want, got.toSet())
            assertEquals(emptyList<String>(), other.toList())  // no RFSENSOR records unasked, no retunes
            assertEquals("kr-sonde kept up with the playback", 0L, st[2])
        } finally {
            feed.close()
        }
    }

    @Test fun uatFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val rec = File(host, "fixtures/uat.cu8")
        val expected = File(host, "fixtures/uat.expected")
        assumeTrue(rec.isFile && expected.isFile)
        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val rejected = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = FileFeed(rec, 2L * 2_083_334, paced = false, loops = 1)
        val d = DecoderProcess("e2e uat", listOf(File(host, "bin/uat_test").path, "-"), feed) { line ->
            val r = UatAdapter.record(line)
            if (r == null) rejected += line else got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), UatAdapter.JSON_TYPE, 1790000000, 0, r))
        }
        d.start()
        waitFor(d, 60)
        Thread.sleep(200)
        assertEquals(emptyList<String>(), rejected.toList())
        assertEquals(expected.readText().trim().toInt(), got.size)
        assertTrue(got.all { it.first == "uat978" })
        val addresses = got.map { it.second.getString("address") }.toSet()
        assertTrue("a66ef1" in addresses)
        assertTrue(got.any { it.second.has("lat") && it.second.has("callsign") })
        d.stop()
    }
}
