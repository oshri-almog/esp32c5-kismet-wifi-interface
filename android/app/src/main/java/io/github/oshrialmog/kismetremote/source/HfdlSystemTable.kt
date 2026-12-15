package io.github.oshrialmog.kismetremote.source

import java.io.File
import java.util.Locale
import kotlin.math.abs

/**
 * dumphfdl's HFDL system table (its etc/systable.conf, which native/build-native.sh puts in the
 * APK as assets/hfdl/systable.conf): the ground stations, each with its id, name, published
 * location and frequencies. The app hands the file to dumphfdl (--system-table), which names the
 * stations by it, and reads it itself for the channels of a dongle's window ([channels]) and the
 * ground stations' names and locations in their records (HfdlAdapter).
 *
 * The file is libconfig's format; this reads the part of it dumphfdl writes and ships: a
 * "version", and "stations", a list of groups of id, lat, lon, frequencies (kHz) and name.
 */
class HfdlSystemTable(val version: Int, val stations: List<Station>) {
    data class Station(val id: Int, val name: String, val lat: Double, val lon: Double, val freqsKhz: List<Int>)

    private val byId: Map<Int, Station> = stations.associateBy { it.id }

    fun station(id: Int): Station? = byId[id]

    /** Every station's frequency, kHz, once each, in order */
    val frequenciesKhz: List<Int> get() = stations.flatMap { it.freqsKhz }.toSortedSet().toList()

    /**
     * The HFDL frequencies a dongle at [centreHz] and [sampleRate] hears: those whose channel
     * (the frequency to 1440 Hz above it, where dumphfdl looks: a 3 kHz wide signal) is inside
     * the band the dongle passes, [EDGE_HZ] short of each edge, where the dongle's own filter
     * would take it down.
     */
    fun channels(centreHz: Long, sampleRate: Int): List<Int> {
        val half = sampleRate / 2.0 - EDGE_HZ
        return frequenciesKhz.filter { abs(it * 1000.0 + CHANNEL_OFFSET_HZ - centreHz) <= half }
    }

    companion object {
        /** Where the APK carries it */
        const val ASSET = "hfdl/systable.conf"

        /** A channel's signal, from its frequency (dumphfdl: the frequency is the suppressed carrier's) */
        const val CHANNEL_OFFSET_HZ = 1440.0

        /** How far inside the dongle's band a channel must be: a 3 kHz signal and the anti-alias filter's slope */
        const val EDGE_HZ = 10_000.0

        fun parse(text: String): HfdlSystemTable {
            val noComments = text.lines().joinToString("\n") { line ->
                // libconfig's comments: # and //, outside strings (no station name holds either)
                val i = listOf(line.indexOf('#'), line.indexOf("//")).filter { it >= 0 }.minOrNull()
                if (i == null || line.substring(0, i).count { it == '"' } % 2 == 1) line else line.substring(0, i)
            }
            val version = Regex("""\bversion\s*[=:]\s*(\d+)""").find(noComments)?.groupValues?.get(1)?.toInt()
                ?: throw IllegalArgumentException("the system table has no version")
            val stations = mutableListOf<Station>()
            for (m in Regex("""\{([^{}]*)\}""").findAll(noComments)) {
                val g = m.groupValues[1]
                fun value(key: String): String? = Regex("""\b$key\s*[=:]\s*([^;]+);""").find(g)?.groupValues?.get(1)?.trim()
                val id = value("id")?.toIntOrNull() ?: continue
                val name = value("name")?.removeSurrounding("\"") ?: ""
                val lat = value("lat")?.toDoubleOrNull() ?: Double.NaN
                val lon = value("lon")?.toDoubleOrNull() ?: Double.NaN
                val freqs = value("frequencies")?.trim()?.removePrefix("(")?.removeSuffix(")")?.split(',')
                    ?.mapNotNull { it.trim().toDoubleOrNull()?.let { f -> Math.round(f).toInt() } } ?: emptyList()
                stations += Station(id, name, lat, lon, freqs)
            }
            if (stations.isEmpty()) throw IllegalArgumentException("the system table has no stations")
            return HfdlSystemTable(version, stations)
        }

        fun read(file: File): HfdlSystemTable = parse(file.readText())

        fun khz(hz: Long): String = String.format(Locale.US, "%.0f", hz / 1e3)
    }
}
