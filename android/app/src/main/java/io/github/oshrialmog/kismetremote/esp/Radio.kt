package io.github.oshrialmog.kismetremote.esp

/**
 * The four radios of a sniffer board, with the names each side gives them: the firmware's MODE
 * word, Kismet's mode= word, the PCAP link type the board sends and the one Kismet is handed.
 *
 * V2X is ITS-G5 (IEEE 802.11p: 10 MHz OFDM at 5.9 GHz), received only, and only an ESP32-C5 has
 * it. Its records are the Wi-Fi mode's radiotap ones, but the board labels them 147
 * (LINKTYPE_USER0): firmware without the mode ignores or refuses MODE ITS and goes on with Wi-Fi in
 * 127, and only a link type of its own tells that apart from V2X. Kismet is handed radiotap's 127
 * again, as 802.15.4's 283 becomes 230.
 *
 * HaLow is Wi-Fi HaLow (IEEE 802.11ah / S1G: sub-GHz OFDM around 900 MHz), received only, and runs
 * on a Seeed/Elecrow XIAO ESP32-S3 with a Morse Micro MM6108 module, not on a sniffer ESP32. Its
 * records are radiotap too, in 127 like Wi-Fi, but carry a sub-GHz frequency in the radiotap Channel
 * field; Kismet reads that as S1G. The board does only HaLow, so there is no Wi-Fi fallback to tell
 * apart and it needs no link type of its own.
 */
enum class Radio(
    val modeCommand: String,
    val kismetMode: String,
    val label: String,
    val linktype: Int,
    val kismetDlt: Int,
    val uuidDigit: Int,
    val initialChannel: Int,
    val nameWord: String,
) {
    WIFI("WIFI", "wifi", "Wi-Fi", 127, 127, 1, 6, ""),
    ZIGBEE("802154", "zigbee", "802.15.4 (Zigbee/Thread)", 283, 230, 2, 15, "zigbee"),
    BTLE("BLE", "btle", "Bluetooth LE", 256, 256, 3, 37, "btle"),
    ITS("ITS", "its", "V2X (ITS-G5)", 147, 127, 4, 180, "its"),
    HALOW("HALOW", "halow", "Wi-Fi HaLow (802.11ah)", 127, 127, 5, 28, "halow");

    companion object {
        fun fromKismetMode(word: String?): Radio? = entries.firstOrNull { it.kismetMode == word }
    }
}

/** Which channels a radio can tune to, and the firmware's channel spec. board.py's channel functions. */
object Channels {
    /** The highest channel number of any radio: V2X's 184 (5920 MHz). Wi-Fi's ends at 177. */
    const val MAX_CHANNEL = 184

    /**
     * Bluetooth LE accepts only 37: the controller scans 37, 38 and 39 together. V2X has the
     * 10 MHz channels of ITS-G5, the even ones from 172 to 184 (5860 to 5920 MHz, channel N at
     * 5000 + 5 N MHz), which share no number with Wi-Fi's odd 173 and 177.
     */
    fun isValid(ch: Int, radio: Radio): Boolean = when (radio) {
        Radio.BTLE -> ch == 37
        Radio.ZIGBEE -> ch in 11..26
        Radio.WIFI -> ch in 1..14 ||
            (ch in 36..64 && (ch - 36) % 4 == 0) ||
            (ch in 100..144 && (ch - 100) % 4 == 0) ||
            (ch in 149..177 && (ch - 149) % 4 == 0)
        Radio.ITS -> ch in 172..184 && ch % 2 == 0
        // Wi-Fi HaLow / S1G: a channel number of some regulatory region (the board resolves it
        // against its active region; a number is unique only within a region, so this accepts any
        // region's number). The US plan — the default region, and what halowBandwidth encodes — is
        // 48 channels 1..51, each number fixing its width; other regions reuse numbers at other
        // frequencies. The board scans a set of these and hops natively; each frame's true frequency
        // rides in radiotap.
        Radio.HALOW -> HalowRegions.isValidNumber(ch)
    }

    /**
     * The channel bandwidth (MHz) of a US S1G channel number, or null if it is not a channel:
     * 8 MHz = {12,28,44}; 4 MHz = {8,16,24,32,40,48}; 2 MHz = {2,6,...,50}; 1 MHz = odd 1..51.
     * Centre frequency (MHz) = 902.0 + 0.5*ch. Checked widest-first so each number maps to one width.
     */
    fun halowBandwidth(ch: Int): Int? = when {
        ch in 12..44 && (ch - 12) % 16 == 0 -> 8
        ch in 8..48 && ch % 8 == 0 -> 4
        ch in 2..50 && ch % 4 == 2 -> 2
        ch in 1..51 && ch % 2 == 1 -> 1
        else -> null
    }

    /** The US S1G channel numbers of a given bandwidth (8/4/2/1 MHz), ascending. */
    fun halowChannels(bwMhz: Int): List<Int> = (1..51).filter { halowBandwidth(it) == bwMhz }

    /** The default HaLow scan set: the three 8 MHz channels 12/28/44 (908/916/924 MHz). */
    val DEFAULT_HALOW_CHANNELS: List<Int> = halowChannels(8)

    /** A per-channel dwell (ms) for HaLow hopping that still catches S1G beacons. */
    const val DEFAULT_HALOW_DWELL_MS = 600

    fun all(radio: Radio): List<Int> = (1..MAX_CHANNEL).filter { isValid(it, radio) }

    /**
     * The channels a source lists to Kismet (the report's channel list, which populates Kismet's
     * hop/lock UI): every channel of the radio — except on V2X, which offers only the control
     * channel 180 (the CAMs
     * and DENMs ride there; Kismet would split a wider list a seventh of the way across sources).
     * The board's own default hop set is set separately (the definition's channels= and, for HaLow,
     * the initial hop block), so advertising the full list here does not widen the default scan.
     */
    fun offered(radio: Radio, named: List<Int>): List<Int> =
        if (radio == Radio.ITS) (named + radio.initialChannel).toSortedSet().toList() else all(radio)

    /**
     * A board's channel field when its radio changes: kept only where it still parses (Wi-Fi's
     * 1,6,11 is no list for Zigbee, and BLE has no field). Never to or from V2X or HaLow, whose
     * channels mean nothing on another radio, though a range may hold some of both: Wi-Fi's 149-177
     * would be V2X's 172, 174 and 176.
     */
    fun keptOnRadioChange(spec: String, from: Radio, to: Radio): String =
        spec.takeIf {
            it.isNotBlank() && to != Radio.BTLE &&
                (from == to || (from != Radio.ITS && to != Radio.ITS && from != Radio.HALOW && to != Radio.HALOW)) &&
                runCatching { parseSpec(it, to) }.isSuccess
        } ?: ""

    /** "6", "1,6,11", "1-11" or "1-13,36,149-165" to an ordered list without duplicates. */
    fun parseSpec(spec: String, radio: Radio): List<Int> {
        val out = mutableListOf<Int>()
        for (raw in spec.split(",")) {
            val part = raw.trim()
            require(part.isNotEmpty()) { "empty entry in channel list '$spec'" }
            val picked = if ('-' in part) {
                val low = part.substringBefore('-').trim().toIntOrNull()
                val high = part.substringAfter('-').trim().toIntOrNull()
                require(low != null && high != null) { "'$part' is not a channel range like 1-11" }
                require(high >= low) { "the range '$part' runs backwards" }
                (low..high).filter { isValid(it, radio) }.also {
                    require(it.isNotEmpty()) { "no ${radio.label} channels in the range '$part'" }
                }
            } else {
                val ch = part.toIntOrNull()
                require(ch != null) { "'$part' is not a channel number" }
                require(isValid(ch, radio)) { "$ch is not a ${radio.label} channel" }
                listOf(ch)
            }
            picked.forEach { if (it !in out) out.add(it) }
        }
        require(out.isNotEmpty()) { "empty channel list" }
        return out
    }

    /** The shortest spec the firmware reads back as these channels: [1, 6, 11, 36, 40, 44] is "1,6,11,36-44". */
    fun formatSpec(channels: Collection<Int>, radio: Radio): String {
        val wanted = channels.toSortedSet().toList()
        // HaLow: always explicit numbers. The monitor firmware's parser reads integers, not ranges,
        // and an S1G range would span bandwidths (e.g. "12-28" covers 1/2/4/8 MHz channels alike).
        if (radio == Radio.HALOW) return wanted.joinToString(",")
        val valid = all(radio)
        val parts = mutableListOf<String>()
        var i = 0
        while (i < wanted.size) {
            var j = i
            while (j + 1 < wanted.size && wanted[j] in valid && wanted[j + 1] in valid &&
                valid.indexOf(wanted[j + 1]) == valid.indexOf(wanted[j]) + 1
            ) j++
            parts.add(if (i == j) "${wanted[i]}" else "${wanted[i]}-${wanted[j]}")
            i = j + 1
        }
        return parts.joinToString(",")
    }
}
