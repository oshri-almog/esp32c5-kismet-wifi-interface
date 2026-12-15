package io.github.oshrialmog.kismetremote.source

import android.content.Context
import java.io.File
import java.io.IOException
import java.util.Locale
import java.util.concurrent.TimeUnit

/**
 * dumphfdl as the app runs it (libdumphfdl.so: native/hfdl/, dumphfdl 1.7.0, a program of its
 * own, GPL-3.0): the dongle's 8-bit I/Q on its stdin, one JSON line a decoded PDU on its stdout,
 * nothing else written (no files, no network, no statistics).
 */
object HfdlProgram {
    const val PROGRAM = "libdumphfdl.so"

    /**
     * dumphfdl's command for a window at [centreHz] of [rate] S/s and its [channelsKhz]: reads
     * stdin as unsigned 8-bit I/Q (the dongle's), names the ground stations by the system table
     * [systemTable], and prints each decoded PDU as JSON on stdout. Only decoded PDUs (no
     * --output-corrupted-pdus, no --output-mpdus, no raw frames).
     */
    fun command(exe: String, centreHz: Long, rate: Int, systemTable: String, channelsKhz: List<Int>): List<String> = listOf(
        exe, "--iq-file", "-", "--sample-format", "CU8", "--sample-rate", rate.toString(),
        "--centerfreq", String.format(Locale.US, "%.3f", centreHz / 1e3), "--system-table", systemTable,
        "--output", "decoded:json:file:path=-",
    ) + channelsKhz.map { it.toString() }

    /**
     * Why dumphfdl refuses [command] (its options, its system table, its channels), or cannot be
     * run at all; null when it takes them. It is run once with them on an empty input (stdin
     * /dev/null): it sets everything up as for the dongle, reads the end of its input at once and
     * exits with status 0; any problem it finds first is status 1, its reason its last line on
     * stderr. The app asks before it opens the dongle (RtlSource.openHfdl), so that such a problem
     * is named once, on the card and in Kismet's open report, not by a dumphfdl that exits and is
     * started again for ever. [Check.rejected] tells a refusal from a check that could not be made
     * (no answer in time on a loaded phone, killed), which is no reason to stop: a status of 1 to
     * 127 is dumphfdl's own word, one of 128 and up ([SIGNALLED]) a signal that ended it (the
     * low-memory killer's 137, a crash's 139).
     */
    fun check(command: List<String>, timeoutMs: Long = 15_000): Check? {
        val pb = ProcessBuilder(command).redirectInput(ProcessBuilder.Redirect.from(File("/dev/null"))).redirectErrorStream(true)
        val p = try {
            pb.start()
        } catch (e: IOException) {
            return Check("dumphfdl cannot be started: ${e.message}", rejected = true)
        }
        val lines = mutableListOf<String>()
        val reader = Thread({
            try {
                p.inputStream.bufferedReader().forEachLine { synchronized(lines) { lines += it } }
            } catch (_: IOException) {
            }
        }, "dumphfdl-check").apply {
            isDaemon = true
            start()
        }
        if (!p.waitFor(timeoutMs, TimeUnit.MILLISECONDS)) {
            p.destroyForcibly()
            return Check("dumphfdl did not end on an empty input in ${timeoutMs / 1000} s", rejected = false)
        }
        reader.join(1000)
        val status = p.exitValue()
        if (status == 0) return null
        // its last line on stderr: never a decoded PDU's, as it had no samples to decode
        val last = synchronized(lines) { lines.lastOrNull { it.isNotBlank() } }?.trim()?.take(200)
        return Check(
            if (last != null) "$last (status $status)" else "dumphfdl ended with status $status",
            rejected = status < SIGNALLED,
        )
    }

    /** An exit status of this or more: the process was ended by a signal (128 + its number), not by its own word */
    const val SIGNALLED = 128

    /** Why [check] did not pass: [rejected], dumphfdl said no or cannot run; else the check could not be made */
    data class Check(val why: String, val rejected: Boolean)

    /**
     * The APK's system table (assets/hfdl/systable.conf), copied to the app's files where
     * dumphfdl can read it; again whenever the APK's differs (a new version of the app).
     */
    fun systemTable(context: Context): File {
        val bytes = context.assets.open(HfdlSystemTable.ASSET).use { it.readBytes() }
        val f = File(context.filesDir, HfdlSystemTable.ASSET)
        if (!f.isFile || !f.readBytes().contentEquals(bytes)) {
            f.parentFile?.mkdirs()
            val tmp = File(f.path + ".new")
            tmp.writeBytes(bytes)
            if (!tmp.renameTo(f)) {
                f.delete()
                tmp.renameTo(f)
            }
        }
        return f
    }
}
