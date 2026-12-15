package io.github.oshrialmog.kismetremote

import android.content.Context

/**
 * The licence notice and texts the APK carries in assets/licenses/, shown under Settings,
 * Licences: what is in the app and under which licence (COPYING.md), where the source of its GPL
 * programs is (SOURCES.txt: this repository's commit and the upstream versions it was built
 * from), and the licences' texts. The GPL and LGPL texts are copied from the fetched sources
 * themselves by native/build-native.sh, with COPYING.md and SOURCES.txt, and so are the MIT notices
 * of libacars and liquid-dsp and the BSD notices of libcsdr and asn1c, which the HFDL decoder
 * links; the Apache-2.0, MIT and
 * MPL-2.0 texts are in app/src/main/assets/licenses/ (MPL-2.0: the Public Suffix List in OkHttp).
 * With the bundled firmware comes [FIRMWARE_NOTICES], the notices of the third-party parts it
 * links (build-env/bundle-firmware.sh, from build-env/firmware-notices.txt).
 */
object Licences {
    const val DIR = "licenses"

    /** The bundled firmware's third-party notices: in the APK whenever assets/firmware/ is */
    const val FIRMWARE_NOTICES = "FIRMWARE-THIRD-PARTY.txt"

    /** Every file the APK must carry, in the order shown */
    val REQUIRED: List<String> = listOf(
        "COPYING.md", "SOURCES.txt", "GPL-2.0.txt", "GPL-3.0.txt", "LGPL-2.1.txt", "Apache-2.0.txt", "MIT.txt",
        "MPL-2.0.txt", "MIT-libacars.txt", "MIT-liquid-dsp.txt", "BSD-libcsdr.txt", "BSD-asn1c.txt",
    )

    /** The files an APK must carry: [REQUIRED], and [FIRMWARE_NOTICES] when it bundles the firmware */
    fun required(firmwareBundled: Boolean): List<String> = if (firmwareBundled) REQUIRED + FIRMWARE_NOTICES else REQUIRED

    private val ORDER = REQUIRED + FIRMWARE_NOTICES

    /** Files in the order shown: the required ones first, any other after them */
    fun ordered(names: Collection<String>): List<String> =
        names.sortedWith(compareBy({ ORDER.indexOf(it).let { i -> if (i < 0) ORDER.size else i } }, { it }))

    /**
     * The Licences screen's summary of COPYING.md: no one licence covers the app, so each part's.
     * The buttons below it show the whole notice.
     */
    const val SUMMARY = "No one licence covers the app as a whole; each part keeps its own. The app's own code is MIT, " +
        "its libraries Apache-2.0 (with one MPL-2.0 data file of OkHttp's); its native library (the ADS-B, UAT and " +
        "FLARM-band decoders) and kr-sonde GPL-2.0-or-later; rtl_433 GPL-2.0-only; the radiosonde decoders GPL-3.0; " +
        "dumpvdl2 (VDL2) GPL-3.0-or-later and acarsdec (ACARS) GPL-2.0-only, each with libacars (MIT); the HFDL " +
        "decoder (dumphfdl, with libacars and liquid-dsp, MIT, FFTW and libconfig) GPL-3.0-or-later; iridium-sniffer, with " +
        "FFTW, GPL-3.0-or-later; kr-aero, the Inmarsat Aero decoder, GPL-3.0-or-later as a whole, with JAERO's MIT " +
        "and libcorrect's BSD-3-Clause code; rtl_433 and each decoder a " +
        "program of its own. The bundled ESP32 firmware is MIT and Apache-2.0, with the third-party notices " +
        "shown here. The GPL programs' source: this repository at the app's commit, and the upstream versions " +
        "it was built from."

    fun title(name: String): String = when (name) {
        "COPYING.md" -> "What is in the app"
        "SOURCES.txt" -> "Source code"
        FIRMWARE_NOTICES -> "The firmware's third-party notices"
        else -> name.removeSuffix(".txt")
    }

    fun names(ctx: Context): List<String> = ordered(ctx.assets.list(DIR)?.toList() ?: emptyList())

    fun read(ctx: Context, name: String): String = ctx.assets.open("$DIR/$name").bufferedReader().use { it.readText() }
}
