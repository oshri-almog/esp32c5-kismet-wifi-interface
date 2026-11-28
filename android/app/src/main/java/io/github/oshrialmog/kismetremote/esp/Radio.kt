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
    ITS("ITS", "its", "V2X (ITS-G5)", 147, 127, 4, 180, "its");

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
    }

    fun all(radio: Radio): List<Int> = (1..MAX_CHANNEL).filter { isValid(it, radio) }

    /**
     * The channels a source offers Kismet, which Kismet hops unless the definition names its own:
     * every channel of the radio, but on V2X only the control channel, 180, as Bluetooth LE offers
     * only 37. Kismet splits a channel list between the sources that share it, and on all seven the
     * control channel, which carries the CAMs and DENMs, would be heard a seventh of the time. The
     * channels the board's channel field names (the definition's channels=) are offered as well.
     */
    fun offered(radio: Radio, named: List<Int>): List<Int> =
        if (radio == Radio.ITS) (named + radio.initialChannel).toSortedSet().toList() else all(radio)

    /**
     * A board's channel field when its radio changes: kept only where it still parses (Wi-Fi's
     * 1,6,11 is no list for Zigbee, and BLE has no field). Never to or from V2X, whose channels
     * mean nothing on another radio, though a range may hold some of both: Wi-Fi's 149-177 would
     * be V2X's 172, 174 and 176.
     */
    fun keptOnRadioChange(spec: String, from: Radio, to: Radio): String =
        spec.takeIf {
            it.isNotBlank() && to != Radio.BTLE && (from == to || (from != Radio.ITS && to != Radio.ITS)) &&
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
