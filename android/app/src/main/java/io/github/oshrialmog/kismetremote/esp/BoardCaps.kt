package io.github.oshrialmog.kismetremote.esp

import android.content.Context
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.usb.CdcAcmPort
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors

/**
 * What a board's firmware says it can do, from its reply to a "CAPS" command:
 *   "<<CAPS>> v=1 chip=<idf-target> radios=<csv>[ region=<cc> regions=<csv>,ALL]"
 * [radios] are the radios this firmware can actually capture with, so the app offers only those
 * (a plain ESP32-C5 reports wifi,ble,802154,its and NOT halow; a HaLow MM6108 board reports only
 * halow). [region]/[regions] come from the HaLow monitor firmware for the region picker. Firmware
 * from before CAPS answers nothing, and then caps are unknown and every radio is offered as before.
 */
data class BoardCaps(
    val chip: String,
    val radios: Set<Radio>,
    val region: HalowRegion? = null,
    val regions: List<HalowRegion> = emptyList(),
) {
    companion object {
        const val MARKER = "<<CAPS>>"

        /** A radios= / regions= token to our enum; unknown tokens are dropped. */
        private fun radioOf(token: String): Radio? = when (token.lowercase()) {
            "wifi" -> Radio.WIFI
            "ble", "bt", "btle", "bluetooth" -> Radio.BTLE
            "802154", "zigbee", "thread" -> Radio.ZIGBEE
            "its", "v2x", "itsg5" -> Radio.ITS
            "halow", "s1g", "80211ah" -> Radio.HALOW
            else -> null
        }

        /**
         * Parse one CAPS line (anywhere in [text]); null if there is none. Tolerant of extra/unknown
         * key=value tokens and of ordering, so later firmware can add fields without breaking this.
         */
        fun parse(text: String): BoardCaps? {
            val start = text.indexOf(MARKER)
            if (start < 0) return null
            val line = text.substring(start + MARKER.length).substringBefore('\n').trim()
            var chip = ""
            var radios = emptySet<Radio>()
            var region: HalowRegion? = null
            var regions = emptyList<HalowRegion>()
            for (tok in line.split(Regex("\\s+"))) {
                val eq = tok.indexOf('=')
                if (eq <= 0) continue
                val key = tok.substring(0, eq)
                val value = tok.substring(eq + 1)
                when (key) {
                    "chip" -> chip = value
                    "radios" -> radios = value.split(",").mapNotNull { radioOf(it) }.toSet()
                    "region" -> region = HalowRegion.fromCode(value)
                    "regions" -> regions = value.split(",").mapNotNull { HalowRegion.fromCode(it) }
                }
            }
            if (radios.isEmpty() && chip.isEmpty()) return null
            return BoardCaps(chip, radios, region, regions)
        }
    }
}

/**
 * The capabilities learnt from each board (by MAC), and the probe that learns them. The capture
 * screen probes an idle board once when it appears; the result gates which radio chips that board
 * offers. Kept in memory only — re-probed each run, so a board reflashed to other firmware updates
 * on its own. A board that is capturing is never probed (its BoardLink holds the port).
 */
object Capabilities {
    private val _caps = MutableStateFlow<Map<String, BoardCaps>>(emptyMap())
    val caps: StateFlow<Map<String, BoardCaps>> = _caps

    private val probing = ConcurrentHashMap.newKeySet<String>()
    // One probe at a time: opening a USB serial port is exclusive and cheap to serialise.
    private val worker = Executors.newSingleThreadExecutor { r -> Thread(r, "caps-probe").apply { isDaemon = true } }

    fun of(mac: String): BoardCaps? = _caps.value[mac]

    fun note(mac: String, c: BoardCaps) = _caps.update { it + (mac to c) }

    /** Forget a board's caps (e.g. after it is reflashed) so the next [ensureProbed] learns them afresh. */
    fun forget(mac: String) {
        _caps.update { it - mac }
        probing.remove(mac)
    }

    /**
     * Probe [mac] for its CAPS unless its caps are already known or a probe is in flight. Safe to
     * call often (from recomposition): it opens the board only once. Never call for a board that is
     * capturing — pass busy = true for those so they are skipped without opening the port.
     */
    fun ensureProbed(context: Context, mac: String, busy: Boolean) {
        if (busy || mac in _caps.value || !probing.add(mac)) return
        val appContext = context.applicationContext
        worker.execute {
            try {
                probeNow(appContext, mac)?.let { note(mac, it) }
            } catch (e: Exception) {
                AppLog.d("caps probe $mac: ${e.message}")
            } finally {
                probing.remove(mac)
            }
        }
    }

    /** Opens the board, sends CAPS, and reads its reply (or null within [TIMEOUT_MS]). Blocking. */
    private fun probeNow(context: Context, mac: String): BoardCaps? {
        val device = UsbDevices.find(context, DeviceKind.ESP, mac) ?: return null
        if (!UsbDevices.manager(context).hasPermission(device)) return null  // don't prompt from a probe
        val port = try {
            CdcAcmPort.open(context, device)
        } catch (e: Exception) {
            return null  // busy (a capture has it) or gone: try again next time
        }
        try {
            port.write("CAPS\n".toByteArray(Charsets.US_ASCII))
            val sb = StringBuilder()
            val buf = ByteArray(4096)
            val deadline = System.nanoTime() + TIMEOUT_MS * 1_000_000L
            while (System.nanoTime() < deadline) {
                val n = port.read(buf, READ_MS)
                if (n > 0) {
                    sb.append(String(buf, 0, n, Charsets.US_ASCII))
                    val caps = BoardCaps.parse(sb.toString())
                    if (caps != null) {
                        AppLog.i("$mac caps: chip=${caps.chip} radios=${caps.radios.joinToString(",") { it.name }}")
                        return caps
                    }
                }
            }
            return null
        } finally {
            port.close()
        }
    }

    private const val TIMEOUT_MS = 1500L
    private const val READ_MS = 150
}
