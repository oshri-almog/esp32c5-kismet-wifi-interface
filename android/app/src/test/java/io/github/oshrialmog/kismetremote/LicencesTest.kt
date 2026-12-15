package io.github.oshrialmog.kismetremote

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.util.zip.ZipFile

/**
 * The licence notice (native/COPYING.md) names every part of the APK, and the APK carries it
 * with the licences' texts and where the source is (assets/licenses: Licences). Gradle passes
 * kr.nativedir, kr.appdir and kr.apkdir; the files native/build-native.sh makes are checked once
 * it ran, and every file of the APKs built, once there are some.
 */
class LicencesTest {
    private val native = File(System.getProperty("kr.nativedir") ?: "../native")
    private val app = File(System.getProperty("kr.appdir") ?: ".")
    private val notice = File(native, "COPYING.md").readText()

    @Test fun theNoticeNamesEveryPartOfTheApk() {
        // every native library and program in the APK: the build's, and AndroidX's own
        val libs = mutableSetOf(
            "libkrnative.so", "librtl_433.so", "libkrsonde.so", "libdft_detect.so", "librs41mod.so", "libdfm09mod.so",
            "libm10m20mod.so", "libimet4iq.so", "libimet54mod.so", "libmts01mod.so", "libdumpvdl2.so", "libacarsdec.so",
            "libdumphfdl.so", "libiridium_sniffer.so", "libkraero.so", "libandroidx.graphics.path.so",
        )
        File(native, "out/jniLibs/arm64-v8a").listFiles()?.forEach { libs += it.name }
        for (l in libs) assertTrue("COPYING.md does not name $l", notice.contains(l))
        // every library the app is built with, by its group
        val groups = Regex("""implementation\("([^:"]+):""").findAll(File(app, "build.gradle.kts").readText())
            .map { it.groupValues[1] }.toSet() + Regex("""platform\("([^:"]+):""").findAll(File(app, "build.gradle.kts").readText())
            .map { it.groupValues[1] }
        assertTrue(groups.isNotEmpty())
        for (g in groups) {
            assertTrue("COPYING.md does not name $g", notice.contains(g) || notice.contains(g.substringBeforeLast('.')))
        }
        // and their licences, the bundled firmware's among them, with its third-party notices
        for (k in listOf("MIT", "Apache-2.0", "GPL-2.0-or-later", "GPL-2.0-only", "GPL-3.0", "LGPL-2.1", "MPL-2.0", "ESP-IDF", "assets/firmware", Licences.FIRMWARE_NOTICES)) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
        // the HFDL decoder's parts, and its system table
        for (k in listOf("dumphfdl", "libacars", "liquid-dsp", "FFTW", "libconfig", "hfdl/glib/", "assets/hfdl/systable.conf", "MIT-libacars.txt", "MIT-liquid-dsp.txt", "BSD-libcsdr.txt", "BSD-asn1c.txt")) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
        // GPL-2.0-only code never in the library the Apache-2.0 code shares its process with
        assertTrue(notice.contains("GPL-2.0-only code never goes into it"))
        // the third-party code rtl_433 compiles in, and the notice jsmn's MIT licence asks for
        for (k in listOf("mongoose", "jsmn", "Copyright (c) 2010 Serge A. Zaitsev", "The above copyright notice and this permission notice shall be included")) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
        // the airband decoders: GPL-3.0 and GPL-2.0-only apart, and the notices of what they compile in
        assertTrue(notice.contains("GPL-3.0 and GPL-2.0-only code never go into one program"))
        for (k in listOf("libacars", "Copyright (c) 2018-2023 Tomasz Lemiech", "cJSON", "Copyright (c) 2009-2017 Dave Gamble", "Lev Walkin", "glibshim")) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
        // iridium-sniffer: FFTW linked in, the MIT notices of what it compiles in, and never its AGPL voice codec
        for (k in listOf("GPL-3.0-or-later", "FFTW", "Copyright (c) 2009-2017 Dave Gamble", "Copyright (c) 2020 Felipe Kersting", "AGPL code is never built", "-DENABLE_VOICE=OFF")) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
        // kr-aero's: JAERO's MIT notice and libcorrect's BSD-3-Clause one, whose binary form must carry it
        for (k in listOf("Copyright (c) 2015-2019 Jonathan Olds", "Copyright (c) 2016, Brian Armstrong", "BSD-3-Clause",
            "Redistributions in binary form must reproduce the above copyright notice", "hilbert_usb.h")) {
            assertTrue("COPYING.md does not say $k", notice.contains(k))
        }
    }

    /**
     * The Licences screen's summary sentence says what COPYING.md says, not "the app is MIT": each
     * kind of part with its licence, rtl_433 GPL-2.0-only, kr-sonde, the Apache-2.0 libraries and
     * OkHttp's MPL-2.0 data file, the firmware.
     */
    @Test fun theScreensSummaryAgreesWithTheNotice() {
        val s = Licences.SUMMARY
        for (k in listOf("No one licence covers the app", "MIT", "Apache-2.0", "MPL-2.0", "GPL-2.0-or-later", "kr-sonde", "rtl_433 GPL-2.0-only", "GPL-3.0", "dumpvdl2", "acarsdec", "libacars", "HFDL decoder", "iridium-sniffer", "FFTW", "kr-aero", "BSD-3-Clause", "firmware", "source")) {
            assertTrue("the summary does not say $k", s.contains(k))
        }
        assertTrue(notice.contains("no one licence covers the APK as a whole"))
        assertTrue(!s.contains("The app is MIT"))
    }

    /**
     * What the notice calls a file of the APK: its directory or kind for the libraries' and the
     * build's files, its own path for any other; null for the signature, which is not a part.
     */
    private fun apkPart(entry: String): String? = when {
        entry.startsWith("lib/") -> entry.substringAfterLast('/')
        entry.startsWith("res/") -> "res/"
        Regex("classes\\d*\\.dex").matches(entry) -> "classes*.dex"
        entry.startsWith("META-INF/") && Regex(".*\\.(MF|SF|RSA|DSA|EC)").matches(entry) -> null
        entry.startsWith("META-INF/") && entry.endsWith(".version") -> "META-INF/*.version"
        entry.startsWith("META-INF/services/") -> "META-INF/services/"
        entry.startsWith("META-INF/com/android/build/gradle/") -> "META-INF/com/android/build/gradle/"
        entry.startsWith("kotlin/") -> "kotlin/"
        entry.startsWith("okhttp3/internal/publicsuffix/") -> "okhttp3/internal/publicsuffix/"
        entry.startsWith("assets/licenses/") -> "assets/licenses/"
        entry.startsWith("assets/firmware/") -> "assets/firmware/"
        entry.startsWith("assets/dexopt/") -> "assets/dexopt/"
        else -> entry
    }

    /**
     * Every file in the APKs built is named by the notice, as a part (apkPart) of its own: none is
     * in the APK without the notice saying what it is and under which licence. OkHttp's Public
     * Suffix List (MPL-2.0) was such a file. Skipped before an APK is built.
     */
    @Test fun theNoticeNamesEveryFileInTheApk() {
        val apks = File(System.getProperty("kr.apkdir") ?: "build/outputs/apk").walkTopDown().filter { it.isFile && it.name.endsWith(".apk") }.toList()
        assumeTrue("no APK built yet", apks.isNotEmpty())
        for (apk in apks) {
            val parts = ZipFile(apk).use { z -> z.entries().asSequence().filter { !it.isDirectory }.mapNotNull { apkPart(it.name) }.toSortedSet() }
            assertTrue(parts.isNotEmpty())
            for (part in parts) assertTrue("COPYING.md does not name ${apk.name}'s $part", notice.contains(part))
        }
    }

    @Test fun theApkCarriesTheLicencesAndWhereTheSourceIs() {
        val committed = File(app, "src/main/assets/licenses")
        assertTrue(File(committed, "Apache-2.0.txt").readText().trimStart().startsWith("Apache License"))
        assertTrue(File(committed, "MIT.txt").readText().contains("MIT License"))
        assertTrue(File(committed, "MPL-2.0.txt").readText().startsWith("Mozilla Public License Version 2.0"))
        val built = File(native, "out/assets/licenses")
        assumeTrue("native/build-native.sh has not run", built.isDirectory)
        val all: Set<String> = (committed.list()?.toList() ?: emptyList<String>()).toSet() + (built.list()?.toList() ?: emptyList())
        for (n in Licences.REQUIRED) assertTrue("the APK lacks licenses/$n", n in all)
        assertTrue(File(built, "GPL-2.0.txt").readText().contains("Version 2, June 1991"))
        assertTrue(File(built, "GPL-3.0.txt").readText().contains("Version 3, 29 June 2007"))
        assertTrue(File(built, "LGPL-2.1.txt").readText().contains("Version 2.1, February 1999"))
        assertTrue(File(built, "MIT-libacars.txt").readText().contains("Tomasz Lemiech"))
        assertTrue(File(built, "MIT-liquid-dsp.txt").readText().contains("Joseph Gaeddert"))
        // the BSD notices libdumphfdl.so's binary must carry: libcsdr's and asn1c's, conditions and all
        val libcsdr = File(built, "BSD-libcsdr.txt").readText()
        assertTrue(libcsdr.contains("Copyright (c) 2014, Andras Retzler"))
        assertTrue(libcsdr.contains("Redistributions in binary form must reproduce the above copyright"))
        assertTrue(libcsdr.contains("EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."))
        val asn1c = File(built, "BSD-asn1c.txt").readText()
        assertTrue(asn1c.contains("asn1c, Copyright (c) 2003-2017 Lev Walkin"))
        assertTrue(asn1c.contains("X/IO Labs"))
        assertTrue(asn1c.contains("Redistributions in binary form must reproduce the above copyright"))
        assertTrue(asn1c.contains("SUCH DAMAGE."))
        assertEquals(notice, File(built, "COPYING.md").readText())
        // every upstream source at the version sources.env pins
        val sources = File(built, "SOURCES.txt").readText()
        val pins = Regex("""^[A-Z0-9]+_(REPO|REF)=(\S+)$""", RegexOption.MULTILINE).findAll(File(native, "sources.env").readText())
            .map { it.groupValues[2] }.toList()
        assertTrue(pins.size >= 12)
        for (p in pins) assertTrue("SOURCES.txt lacks $p", sources.contains(p))
        // FFTW, a release tarball: by its URL and SHA-256
        for (p in Regex("""^FFTW_(URL|SHA256)=(\S+)$""", RegexOption.MULTILINE).findAll(File(native, "sources.env").readText()).map { it.groupValues[2] }) {
            assertTrue("SOURCES.txt lacks $p", sources.contains(p))
        }
        assertTrue(sources.contains("commit"))
        // and the tarball sources.env pins by its hash
        val fftw = Regex("""^FFTW_SHA256=(\S+)$""", RegexOption.MULTILINE).find(File(native, "sources.env").readText())!!.groupValues[1]
        assertTrue("SOURCES.txt lacks FFTW's SHA-256", sources.contains(fftw))
    }

    @Test fun theyAreShownInOrder() {
        assertEquals(
            listOf("COPYING.md", "SOURCES.txt", "GPL-2.0.txt", "GPL-3.0.txt", "LGPL-2.1.txt", "Apache-2.0.txt", "MIT.txt", "MPL-2.0.txt", "MIT-libacars.txt", "MIT-liquid-dsp.txt", "BSD-libcsdr.txt", "BSD-asn1c.txt", "FIRMWARE-THIRD-PARTY.txt", "other.txt"),
            Licences.ordered(listOf("other.txt", "BSD-asn1c.txt", "MIT-liquid-dsp.txt", "BSD-libcsdr.txt", "MIT-libacars.txt", "MPL-2.0.txt", "FIRMWARE-THIRD-PARTY.txt", "MIT.txt", "GPL-3.0.txt", "SOURCES.txt", "Apache-2.0.txt", "LGPL-2.1.txt", "COPYING.md", "GPL-2.0.txt")),
        )
        assertEquals("What is in the app", Licences.title("COPYING.md"))
        assertEquals("GPL-3.0", Licences.title("GPL-3.0.txt"))
        assertEquals("The firmware's third-party notices", Licences.title(Licences.FIRMWARE_NOTICES))
        assertEquals(Licences.REQUIRED, Licences.required(firmwareBundled = false))
        assertEquals(Licences.REQUIRED + Licences.FIRMWARE_NOTICES, Licences.required(firmwareBundled = true))
    }

    private val buildEnv = File(app, "../build-env")
    private val firmwareNotices = File(buildEnv, "firmware-notices.txt")

    /**
     * The firmware's third-party parts' notices (build-env/firmware-notices.txt, which
     * firmware-notices.sh makes from the ESP-IDF tree): each one's copyright lines, conditions and
     * NOTICE files, as their licences ask of a binary, for the ESP-IDF version the firmware is
     * built with.
     */
    @Test fun theFirmwareNoticesHoldEachPartsNotice() {
        val n = firmwareNotices.readText()
        assertTrue(n.contains("\nESP-IDF: v5.5.5\n"))
        for (k in listOf(
            "Copyright (c) 2001, 2002 Swedish Institute of Computer Science.", // lwIP
            "Copyright (c) 2002-2022, Jouni Malinen <j@w1.fi> and contributors", // wpa_supplicant
            "2. Redistributions in binary form must reproduce the above copyright", // their BSD texts
            "Copyright (C) 2021 Amazon.com, Inc. or its affiliates.", // FreeRTOS
            "Permission is hereby granted, free of charge", // its MIT text
            "Apache Mynewt NimBLE\nCopyright 2015-2022 The Apache Software Foundation", // NimBLE's NOTICE
            "Modifications Copyright 2017-2024 Espressif Systems", // the ESP32-C5's BLE controller's NOTICE
            "The Regents of the University of California.", // NimBLE's queue.h and os_mbuf.c
            "Copyright (c) 2006-2016 Matthew Conte", // TLSF
            "Copyright (c) 1999-2015 Cadence Design Systems, Inc.", // the Xtensa HAL
            "Sam Leffler, Errno Consulting", // net80211, as COPYRIGHT.rst gives it
            "The newlib subdirectory is a collection of software from several sources.", // COPYING.NEWLIB
            "GCC RUNTIME LIBRARY EXCEPTION",
            "Copyrights and Licenses", // ESP-IDF's COPYRIGHT.rst
        )) {
            assertTrue("firmware-notices.txt lacks: $k", n.contains(k))
        }
    }

    /**
     * Every APK that bundles the firmware carries its notices, as firmware-notices.txt holds
     * them, beside the licence texts every APK carries. Skipped before an APK is built.
     */
    @Test fun theBundledFirmwareComesWithItsNotices() {
        val notices = firmwareNotices.readText()
        val assets = File(app, "firmware-assets")
        if (File(assets, "firmware").isDirectory) {
            assertEquals(
                "app/firmware-assets holds the firmware without its notices", notices,
                File(assets, "licenses/${Licences.FIRMWARE_NOTICES}").takeIf { it.isFile }?.readText(),
            )
        }
        val apks = File(System.getProperty("kr.apkdir") ?: "build/outputs/apk").walkTopDown().filter { it.isFile && it.name.endsWith(".apk") }.toList()
        assumeTrue("no APK built yet", apks.isNotEmpty())
        for (apk in apks) {
            ZipFile(apk).use { z ->
                val names = z.entries().asSequence().map { it.name }.toList()
                val firmware = names.any { it.startsWith("assets/firmware/") }
                val licences = names.filter { it.startsWith("assets/licenses/") }.map { it.removePrefix("assets/licenses/") }.toSet()
                for (l in Licences.required(firmware)) assertTrue("${apk.name} lacks licenses/$l", l in licences)
                if (firmware) {
                    val carried = z.getInputStream(z.getEntry("assets/licenses/${Licences.FIRMWARE_NOTICES}")).bufferedReader().use { it.readText() }
                    assertEquals("${apk.name}'s firmware notices", notices, carried)
                }
            }
        }
    }

    /**
     * build-env/bundle-firmware.sh puts the notices in with the firmware, and refuses a build
     * they do not fit: one of another ESP-IDF version, or one whose link map shows a library they
     * do not account for; and one without its link maps (as the CI's firmware artifact was), whose
     * libraries it cannot check, unless FIRMWARE_NOTICES_NO_MAP=1 says so for a local test.
     */
    @Test fun bundlingTheFirmwareTakesItsNoticesAndChecksThem() {
        val python = listOf("/usr/bin/python3", "/usr/local/bin/python3", "/bin/python3").any { File(it).canExecute() }
        assumeTrue("no sh or python3", File("/bin/sh").canExecute() && python)
        val tmp = java.nio.file.Files.createTempDirectory("kr-firmware").toFile()
        var n = 0
        try {
            fun build(idf: String, libs: List<String>): File {
                val d = File(tmp, "build${n++}").apply { mkdirs() }
                File(d, "bootloader").mkdirs()
                File(d, "bootloader/bootloader.bin").writeBytes(ByteArray(16))
                File(d, "app.bin").writeBytes(ByteArray(32))
                File(d, "flasher_args.json").writeText(
                    """{"flash_files": {"0x2000": "bootloader/bootloader.bin", "0x10000": "app.bin"}, "extra_esptool_args": {"chip": "esp32c5"}}""",
                )
                File(d, "project_description.json").writeText("""{"git_revision": "$idf", "app_elf": "app.elf", "project_version": "1"}""")
                File(d, "app.map").writeText(libs.joinToString("") { " .text          0x42000000       0x10 /opt/esp/idf/build/x/$it(x.c.obj)\n" })
                File(d, "bootloader/bootloader.map").writeText(" .text          0x40000000       0x10 /opt/esp/idf/build/b/liblog.a(log.c.obj)\n")
                return d
            }
            fun bundle(d: File, noMap: Boolean = false): Pair<Int, String> {
                val pb = ProcessBuilder("sh", File(buildEnv, "bundle-firmware.sh").path, File(tmp, "out").path, d.path).redirectErrorStream(true)
                if (noMap) pb.environment()["FIRMWARE_NOTICES_NO_MAP"] = "1" else pb.environment().remove("FIRMWARE_NOTICES_NO_MAP")
                val p = pb.start()
                val text = p.inputStream.bufferedReader().use { it.readText() }
                return p.waitFor() to text
            }
            val (ok, okText) = bundle(build("v5.5.5", listOf("liblwip.a", "libesp_wifi.a", "libnet80211.a", "libmain.a", "libc.a")))
            assertEquals(okText, 0, ok)
            assertTrue(okText, okText.contains("6 libraries in its link maps, each accounted for"))
            assertEquals(firmwareNotices.readText(), File(tmp, "out/licenses/${Licences.FIRMWARE_NOTICES}").readText())
            // a library the notices do not account for (cJSON, say)
            val (other, otherText) = bundle(build("v5.5.5", listOf("liblwip.a", "libjson.a")))
            assertEquals(otherText, 1, other)
            assertTrue(otherText, otherText.contains("links libjson.a, which the firmware notices do not account for"))
            // another ESP-IDF version
            val (old, oldText) = bundle(build("v5.4.1", listOf("liblwip.a")))
            assertEquals(oldText, 1, old)
            assertTrue(oldText, oldText.contains("built with ESP-IDF v5.4.1, but the firmware notices"))
            // no link maps, as the CI's firmware artifact had none: refused, unless a local test says so
            for (map in listOf("app.map", "bootloader/bootloader.map")) {
                val d = build("v5.5.5", listOf("liblwip.a", "libjson.a"))
                File(d, map).delete()
                val (none, noneText) = bundle(d)
                assertEquals(noneText, 1, none)
                assertTrue(noneText, noneText.contains("no link map") && noneText.contains(map.substringAfterLast('/')))
            }
            val bare = build("v5.5.5", listOf("liblwip.a"))
            File(bare, "app.map").delete()
            File(bare, "bootloader/bootloader.map").delete()
            val (local, localText) = bundle(bare, noMap = true)
            assertEquals(localText, 0, local)
            assertTrue(localText, localText.contains("FIRMWARE_NOTICES_NO_MAP=1: only its ESP-IDF version was checked"))
        } finally {
            tmp.deleteRecursively()
        }
    }
}
