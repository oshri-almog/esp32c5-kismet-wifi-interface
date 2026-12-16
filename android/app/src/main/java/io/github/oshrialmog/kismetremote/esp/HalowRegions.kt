package io.github.oshrialmog.kismetremote.esp

/**
 * Wi-Fi HaLow (802.11ah / S1G) regulatory regions, generated from the Morse Micro MM-IoT-SDK
 * regulatory database (framework/src/mmregdb/mmregdb.c) by scratchpad/gen_regions.py. These are
 * exactly the domains the HaLow monitor firmware exposes via regulatory_db_domains[], so a channel
 * NUMBER the app sends resolves to the same physical channel on the board. AU is the IEEE
 * 802.11-REVMF subset the SDK makes the AU default. Regenerate (do not hand-edit) if the SDK regdb
 * changes. A channel's identity is its centre frequency; numbers are unique only WITHIN a region
 * (regions reuse numbers for different frequencies), so [ALL] is addressed by frequency, not number.
 */
data class S1gChannel(val number: Int, val bwMhz: Int, val freqKhz: Int)

enum class HalowRegion(val code: String, val label: String) {
    US("US", "United States"),
    CA("CA", "Canada"),
    AU("AU", "Australia"),
    NZ("NZ", "New Zealand"),
    JP("JP", "Japan"),
    KR("KR", "South Korea"),
    EU("EU", "Europe"),
    GB("GB", "United Kingdom"),
    IN("IN", "India"),
    ALL("ALL", "All regions");

    companion object {
        fun fromCode(c: String): HalowRegion? = entries.firstOrNull { it.code.equals(c, ignoreCase = true) }
    }
}

object HalowRegions {
    private val US = listOf(S1gChannel(1, 1, 902500), S1gChannel(2, 2, 903000), S1gChannel(3, 1, 903500), S1gChannel(5, 1, 904500), S1gChannel(6, 2, 905000), S1gChannel(7, 1, 905500), S1gChannel(8, 4, 906000), S1gChannel(9, 1, 906500), S1gChannel(10, 2, 907000), S1gChannel(11, 1, 907500), S1gChannel(12, 8, 908000), S1gChannel(13, 1, 908500), S1gChannel(14, 2, 909000), S1gChannel(15, 1, 909500), S1gChannel(16, 4, 910000), S1gChannel(17, 1, 910500), S1gChannel(18, 2, 911000), S1gChannel(19, 1, 911500), S1gChannel(21, 1, 912500), S1gChannel(22, 2, 913000), S1gChannel(23, 1, 913500), S1gChannel(24, 4, 914000), S1gChannel(25, 1, 914500), S1gChannel(26, 2, 915000), S1gChannel(27, 1, 915500), S1gChannel(28, 8, 916000), S1gChannel(29, 1, 916500), S1gChannel(30, 2, 917000), S1gChannel(31, 1, 917500), S1gChannel(32, 4, 918000), S1gChannel(33, 1, 918500), S1gChannel(34, 2, 919000), S1gChannel(35, 1, 919500), S1gChannel(37, 1, 920500), S1gChannel(38, 2, 921000), S1gChannel(39, 1, 921500), S1gChannel(40, 4, 922000), S1gChannel(41, 1, 922500), S1gChannel(42, 2, 923000), S1gChannel(43, 1, 923500), S1gChannel(44, 8, 924000), S1gChannel(45, 1, 924500), S1gChannel(46, 2, 925000), S1gChannel(47, 1, 925500), S1gChannel(48, 4, 926000), S1gChannel(49, 1, 926500), S1gChannel(50, 2, 927000), S1gChannel(51, 1, 927500))
    private val CA = listOf(S1gChannel(1, 1, 902500), S1gChannel(2, 2, 903000), S1gChannel(3, 1, 903500), S1gChannel(5, 1, 904500), S1gChannel(6, 2, 905000), S1gChannel(7, 1, 905500), S1gChannel(8, 4, 906000), S1gChannel(9, 1, 906500), S1gChannel(10, 2, 907000), S1gChannel(11, 1, 907500), S1gChannel(12, 8, 908000), S1gChannel(13, 1, 908500), S1gChannel(14, 2, 909000), S1gChannel(15, 1, 909500), S1gChannel(16, 4, 910000), S1gChannel(17, 1, 910500), S1gChannel(18, 2, 911000), S1gChannel(19, 1, 911500), S1gChannel(21, 1, 912500), S1gChannel(22, 2, 913000), S1gChannel(23, 1, 913500), S1gChannel(24, 4, 914000), S1gChannel(25, 1, 914500), S1gChannel(26, 2, 915000), S1gChannel(27, 1, 915500), S1gChannel(28, 8, 916000), S1gChannel(29, 1, 916500), S1gChannel(30, 2, 917000), S1gChannel(31, 1, 917500), S1gChannel(32, 4, 918000), S1gChannel(33, 1, 918500), S1gChannel(34, 2, 919000), S1gChannel(35, 1, 919500), S1gChannel(37, 1, 920500), S1gChannel(38, 2, 921000), S1gChannel(39, 1, 921500), S1gChannel(40, 4, 922000), S1gChannel(41, 1, 922500), S1gChannel(42, 2, 923000), S1gChannel(43, 1, 923500), S1gChannel(44, 8, 924000), S1gChannel(45, 1, 924500), S1gChannel(46, 2, 925000), S1gChannel(47, 1, 925500), S1gChannel(48, 4, 926000), S1gChannel(49, 1, 926500), S1gChannel(50, 2, 927000), S1gChannel(51, 1, 927500))
    private val AU = listOf(S1gChannel(28, 1, 916000), S1gChannel(29, 2, 916500), S1gChannel(30, 1, 917000), S1gChannel(31, 4, 917500), S1gChannel(32, 1, 918000), S1gChannel(33, 2, 918500), S1gChannel(34, 1, 919000), S1gChannel(51, 4, 919500), S1gChannel(35, 8, 919500), S1gChannel(36, 1, 920000), S1gChannel(37, 2, 920500), S1gChannel(38, 1, 921000), S1gChannel(39, 4, 921500), S1gChannel(55, 8, 921500), S1gChannel(40, 1, 922000), S1gChannel(41, 2, 922500), S1gChannel(42, 1, 923000), S1gChannel(59, 4, 923500), S1gChannel(43, 8, 923500), S1gChannel(44, 1, 924000), S1gChannel(45, 2, 924500), S1gChannel(46, 1, 925000), S1gChannel(47, 4, 925500), S1gChannel(48, 1, 926000), S1gChannel(49, 2, 926500), S1gChannel(50, 1, 927000))
    private val NZ = listOf(S1gChannel(27, 1, 915500), S1gChannel(29, 1, 916500), S1gChannel(30, 2, 917000), S1gChannel(31, 1, 917500), S1gChannel(32, 4, 918000), S1gChannel(33, 1, 918500), S1gChannel(34, 2, 919000), S1gChannel(35, 1, 919500), S1gChannel(37, 1, 920500), S1gChannel(38, 2, 921000), S1gChannel(39, 1, 921500), S1gChannel(40, 4, 922000), S1gChannel(41, 1, 922500), S1gChannel(42, 2, 923000), S1gChannel(43, 1, 923500), S1gChannel(44, 8, 924000), S1gChannel(45, 1, 924500), S1gChannel(46, 2, 925000), S1gChannel(47, 1, 925500), S1gChannel(48, 4, 926000), S1gChannel(49, 1, 926500), S1gChannel(50, 2, 927000), S1gChannel(51, 1, 927500))
    private val JP = listOf(S1gChannel(9, 1, 921000), S1gChannel(13, 1, 923000), S1gChannel(2, 2, 923500), S1gChannel(15, 1, 924000), S1gChannel(4, 2, 924500), S1gChannel(36, 4, 924500), S1gChannel(17, 1, 925000), S1gChannel(6, 2, 925500), S1gChannel(38, 4, 925500), S1gChannel(19, 1, 926000), S1gChannel(8, 2, 926500), S1gChannel(21, 1, 927000))
    private val KR = listOf(S1gChannel(1, 1, 918000), S1gChannel(2, 2, 918500), S1gChannel(3, 1, 919000), S1gChannel(5, 1, 920000), S1gChannel(6, 2, 920500), S1gChannel(7, 1, 921000), S1gChannel(8, 4, 921500), S1gChannel(9, 1, 922000), S1gChannel(10, 2, 922500), S1gChannel(11, 1, 923000), S1gChannel(18, 1, 926500), S1gChannel(19, 2, 927000), S1gChannel(20, 1, 927500), S1gChannel(22, 1, 928500), S1gChannel(23, 2, 929000), S1gChannel(24, 1, 929500))
    private val EU = listOf(S1gChannel(1, 1, 863500), S1gChannel(2, 2, 864000), S1gChannel(3, 1, 864500), S1gChannel(5, 1, 865500), S1gChannel(6, 2, 866000), S1gChannel(7, 1, 866500), S1gChannel(9, 1, 867500))
    private val GB = listOf(S1gChannel(1, 1, 863500), S1gChannel(2, 2, 864000), S1gChannel(3, 1, 864500), S1gChannel(5, 1, 865500), S1gChannel(6, 2, 866000), S1gChannel(7, 1, 866500), S1gChannel(9, 1, 867500), S1gChannel(33, 1, 917900), S1gChannel(35, 1, 918900))
    private val IN = listOf(S1gChannel(5, 1, 865500), S1gChannel(7, 1, 866500), S1gChannel(9, 1, 867500))
    private val ALL = listOf(S1gChannel(1, 1, 863500), S1gChannel(2, 2, 864000), S1gChannel(3, 1, 864500), S1gChannel(5, 1, 865500), S1gChannel(6, 2, 866000), S1gChannel(7, 1, 866500), S1gChannel(9, 1, 867500), S1gChannel(1, 1, 902500), S1gChannel(2, 2, 903000), S1gChannel(3, 1, 903500), S1gChannel(5, 1, 904500), S1gChannel(6, 2, 905000), S1gChannel(7, 1, 905500), S1gChannel(8, 4, 906000), S1gChannel(9, 1, 906500), S1gChannel(10, 2, 907000), S1gChannel(11, 1, 907500), S1gChannel(12, 8, 908000), S1gChannel(13, 1, 908500), S1gChannel(14, 2, 909000), S1gChannel(15, 1, 909500), S1gChannel(16, 4, 910000), S1gChannel(17, 1, 910500), S1gChannel(18, 2, 911000), S1gChannel(19, 1, 911500), S1gChannel(21, 1, 912500), S1gChannel(22, 2, 913000), S1gChannel(23, 1, 913500), S1gChannel(24, 4, 914000), S1gChannel(25, 1, 914500), S1gChannel(26, 2, 915000), S1gChannel(27, 1, 915500), S1gChannel(28, 1, 916000), S1gChannel(28, 8, 916000), S1gChannel(29, 1, 916500), S1gChannel(29, 2, 916500), S1gChannel(30, 1, 917000), S1gChannel(30, 2, 917000), S1gChannel(31, 1, 917500), S1gChannel(31, 4, 917500), S1gChannel(33, 1, 917900), S1gChannel(32, 1, 918000), S1gChannel(32, 4, 918000), S1gChannel(33, 1, 918500), S1gChannel(33, 2, 918500), S1gChannel(35, 1, 918900), S1gChannel(34, 1, 919000), S1gChannel(34, 2, 919000), S1gChannel(35, 1, 919500), S1gChannel(51, 4, 919500), S1gChannel(35, 8, 919500), S1gChannel(36, 1, 920000), S1gChannel(37, 1, 920500), S1gChannel(37, 2, 920500), S1gChannel(38, 1, 921000), S1gChannel(38, 2, 921000), S1gChannel(39, 1, 921500), S1gChannel(39, 4, 921500), S1gChannel(55, 8, 921500), S1gChannel(40, 1, 922000), S1gChannel(40, 4, 922000), S1gChannel(41, 1, 922500), S1gChannel(41, 2, 922500), S1gChannel(42, 1, 923000), S1gChannel(42, 2, 923000), S1gChannel(43, 1, 923500), S1gChannel(2, 2, 923500), S1gChannel(59, 4, 923500), S1gChannel(43, 8, 923500), S1gChannel(44, 1, 924000), S1gChannel(44, 8, 924000), S1gChannel(45, 1, 924500), S1gChannel(45, 2, 924500), S1gChannel(36, 4, 924500), S1gChannel(46, 1, 925000), S1gChannel(46, 2, 925000), S1gChannel(47, 1, 925500), S1gChannel(6, 2, 925500), S1gChannel(47, 4, 925500), S1gChannel(48, 1, 926000), S1gChannel(48, 4, 926000), S1gChannel(49, 1, 926500), S1gChannel(49, 2, 926500), S1gChannel(50, 1, 927000), S1gChannel(50, 2, 927000), S1gChannel(51, 1, 927500), S1gChannel(22, 1, 928500), S1gChannel(23, 2, 929000), S1gChannel(24, 1, 929500))

    /** The channel plan of a region (ALL = the cross-region union, addressed by frequency). */
    fun channels(region: HalowRegion): List<S1gChannel> = when (region) {
        HalowRegion.US -> US
        HalowRegion.CA -> CA
        HalowRegion.AU -> AU
        HalowRegion.NZ -> NZ
        HalowRegion.JP -> JP
        HalowRegion.KR -> KR
        HalowRegion.EU -> EU
        HalowRegion.GB -> GB
        HalowRegion.IN -> IN
        HalowRegion.ALL -> ALL
    }

    fun numbers(region: HalowRegion): List<Int> = channels(region).map { it.number }
    fun bandwidths(region: HalowRegion): List<Int> = channels(region).map { it.bwMhz }.distinct().sorted()
    fun channelsOfBandwidth(region: HalowRegion, bw: Int): List<S1gChannel> = channels(region).filter { it.bwMhz == bw }
    fun bandwidthOf(region: HalowRegion, number: Int): Int? = channels(region).firstOrNull { it.number == number }?.bwMhz
    fun isValid(region: HalowRegion, number: Int): Boolean = channels(region).any { it.number == number }

    /** Every S1G channel number used by any region. A number is unique only within a region, so this
     * is the loosest "is this a HaLow channel number at all" test, for validating a number before the
     * region it belongs to is known (the board resolves it against its active region). */
    val allNumbers: Set<Int> =
        HalowRegion.entries.filter { it != HalowRegion.ALL }.flatMap { numbers(it) }.toSet()

    fun isValidNumber(number: Int): Boolean = number in allNumbers

    /** The default scan set for a region with no channels chosen: its 8 MHz channels (the US
     * 12/28/44 and the like), or, for a region with no 8 MHz channel, every channel it has. */
    fun defaultNumbers(region: HalowRegion): List<Int> =
        channelsOfBandwidth(region, 8).map { it.number }.ifEmpty { numbers(region) }
}
