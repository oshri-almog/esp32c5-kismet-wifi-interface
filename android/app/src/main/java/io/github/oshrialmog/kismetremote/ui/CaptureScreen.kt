package io.github.oshrialmog.kismetremote.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import io.github.oshrialmog.kismetremote.BuildConfig
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.Settings
import io.github.oshrialmog.kismetremote.esp.Channels
import io.github.oshrialmog.kismetremote.esp.Radio
import io.github.oshrialmog.kismetremote.flash.Chip
import io.github.oshrialmog.kismetremote.flash.Flasher
import io.github.oshrialmog.kismetremote.gps.PhoneGps
import io.github.oshrialmog.kismetremote.rtl.RtlMode
import io.github.oshrialmog.kismetremote.rtl.RtlPreset
import io.github.oshrialmog.kismetremote.rtl.RtlPresets
import io.github.oshrialmog.kismetremote.service.CaptureService
import io.github.oshrialmog.kismetremote.source.CaptureState
import io.github.oshrialmog.kismetremote.source.RtlSource
import io.github.oshrialmog.kismetremote.source.SourceStatus
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.FoundDevice
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import java.util.Locale

@Composable
fun CaptureScreen(modifier: Modifier, onOpenSettings: () -> Unit) {
    val ctx = LocalContext.current
    val running by CaptureState.running.collectAsState()
    val stopping by CaptureState.stopping.collectAsState()
    val sources by CaptureState.sources.collectAsState()
    val app by Settings.app.collectAsState()
    val gps by PhoneGps.status.collectAsState()
    val devices = rememberDevices()

    LazyColumn(modifier.fillMaxWidth(), contentPadding = androidx.compose.foundation.layout.PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Kismet", style = MaterialTheme.typography.titleMedium)
                    if (!app.configured) {
                        Text("No Kismet server set yet.")
                        Button(onClick = onOpenSettings) { Text("Set the server") }
                    } else {
                        Text("${app.endpoint().display} as ${app.nodeName}", style = MaterialTheme.typography.bodyMedium)
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            if (running) {
                                Button(enabled = !stopping, onClick = { CaptureService.stop(ctx) }) {
                                    Text(if (stopping) "Stopping…" else "Stop")
                                }
                                Spacer(Modifier.width(12.dp))
                                Text("${sources.values.count { !it.notRunning }} sources running")
                            } else {
                                Button(onClick = { CaptureService.start(ctx) }) { Text("Start capture") }
                            }
                        }
                    }
                }
            }
        }
        if (app.useGps) {
            item {
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(16.dp)) {
                        Text("Phone GPS", style = MaterialTheme.typography.titleMedium)
                        val loc = gps.location
                        if (loc != null && gps.running) {
                            Text(
                                String.format(Locale.US, "%.6f, %.6f  ±%.0f m  alt %.0f m", loc.latitude, loc.longitude, loc.accuracy, loc.altitude),
                                fontFamily = FontFamily.Monospace,
                            )
                            val age = (System.currentTimeMillis() - loc.time) / 1000
                            Text("${gps.satellitesUsed}/${gps.satellitesSeen} satellites, fix ${age}s old", style = MaterialTheme.typography.bodySmall)
                        } else {
                            Text(if (running) gps.note else "starts with the capture", style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
            }
        }
        item {
            Text("Devices on the hub", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 4.dp))
            if (devices.isEmpty()) Text("No ESP32 board or RTL-SDR dongle is plugged in.", style = MaterialTheme.typography.bodyMedium)
        }
        items(devices, key = { it.device?.deviceName ?: it.id }) { d ->
            DeviceCard(d, running, sources)
        }
    }
}

@Composable
private fun DeviceCard(d: FoundDevice, running: Boolean, sources: Map<String, SourceStatus>) {
    val ctx = LocalContext.current
    val espConfigs by Settings.esp.collectAsState()
    val rtlConfigs by Settings.rtl.collectAsState()
    Card(Modifier.fillMaxWidth(), colors = CardDefaults.cardColors()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(d.title, style = MaterialTheme.typography.titleSmall)
            if (!d.hasPermission) {
                Text("The app needs permission to use it.", style = MaterialTheme.typography.bodySmall)
                OutlinedButton(onClick = {
                    val dev = d.device ?: return@OutlinedButton
                    Thread { UsbDevices.requestPermission(ctx, dev) }.start()
                }) { Text("Allow") }
                return@Column
            }
            val status = sources[(if (d.kind == DeviceKind.ESP) "esp:" else "rtl:") + d.id]
            when (d.kind) {
                DeviceKind.ESP -> EspControls(d.id, espConfigs[d.id] ?: EspConfig(), running, status)
                DeviceKind.RTL -> RtlControls(d.id, rtlConfigs[d.id] ?: RtlConfig(), running)
            }
            if (status != null) StatusLines(status)
        }
    }
}

/**
 * One board: its switch, its radio, and the channels and name it has in Kismet. The switch and
 * the radio apply at once while the capture runs: that board's source stops, or restarts on the
 * new radio, and the other boards go on undisturbed. A board that is off is let go: it can be
 * flashed meanwhile. Its channels and name change while it is off, or before the start.
 *
 * V2X needs an ESP32-C5, but an S3 looks the same on USB (Espressif's one USB-Serial-JTAG id), so
 * it is offered on every board, and the firmware's refusal is what the card and Kismet show. Only a
 * board the flasher has just found to be an S3 is not offered it.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun EspControls(mac: String, cfg: EspConfig, running: Boolean, status: SourceStatus?) {
    val ctx = LocalContext.current
    val flash by Flasher.state.collectAsState()
    // The flasher has the board: the capture may not take it back until it is done
    val flashing = flash.running && flash.board == mac
    val knownS3 = flash.board == mac && flash.chip == Chip.ESP32S3
    fun apply(c: EspConfig) {
        Settings.setEsp(mac, c)
        CaptureService.restartSource(ctx, DeviceKind.ESP, mac)
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Switch(checked = cfg.enabled, enabled = !flashing, onCheckedChange = { apply(cfg.copy(enabled = it)) })
        Spacer(Modifier.width(8.dp))
        Text(
            when {
                flashing && cfg.enabled -> "On, waiting for the flasher"
                flashing -> "Off, being flashed"
                !cfg.enabled -> "Off"
                running && status?.notRunning == true ->
                    if (status.kismet.startsWith(SourceStatus.WAITING)) "On, ${status.kismet}" else "On, not started"
                running -> "Capturing on ${cfg.radio.label}"
                else -> "On, ${cfg.radio.label}"
            },
        )
    }
    // A row that wraps: four chips are about as wide as a small phone's card
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        val choices = listOf("Wi-Fi" to Radio.WIFI, "BLE" to Radio.BTLE, "Zigbee" to Radio.ZIGBEE, "V2X" to Radio.ITS)
        for ((label, radio) in choices) {
            FilterChip(
                selected = cfg.radio == radio,
                // a board on V2X keeps its chip, to be switched away from it
                enabled = !flashing && !(radio == Radio.ITS && knownS3 && cfg.radio != Radio.ITS),
                onClick = {
                    if (cfg.radio != radio) {
                        // A channel list means other channels on another radio: kept only where it
                        // still means them (Channels.keptOnRadioChange)
                        apply(cfg.copy(radio = radio, channels = Channels.keptOnRadioChange(cfg.channels, cfg.radio, radio)))
                    }
                },
                label = { Text(label) },
            )
        }
    }
    if (knownS3) {
        Text("The flasher found this board to be an ESP32-S3, which has no 5 GHz radio: no V2X.", style = MaterialTheme.typography.bodySmall)
    } else if (cfg.radio == Radio.ITS) {
        Text(
            "V2X receives ITS-G5 (802.11p, 5.9 GHz) and never transmits. It needs an ESP32-C5 with current firmware.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
    val editable = !running || !cfg.enabled
    if (cfg.radio != Radio.BTLE) {
        val error = cfg.channels.takeIf { it.isNotBlank() }?.let {
            try {
                Channels.parseSpec(it, cfg.radio); null
            } catch (e: IllegalArgumentException) {
                e.message
            }
        }
        val its = cfg.radio == Radio.ITS
        // On V2X an empty field is the control channel alone, not every channel (Channels.offered)
        val hint = if (its) "The even channels 172 to 184 (5860 to 5920 MHz); 180 is the control channel" else null
        OutlinedTextField(
            value = cfg.channels,
            onValueChange = { Settings.setEsp(mac, cfg.copy(channels = it.replace(" ", ""))) },
            enabled = editable,
            singleLine = true,
            label = { Text(if (its) "Channels Kismet hops (empty: 180 alone)" else "Channels Kismet hops (empty: all)") },
            placeholder = {
                Text(
                    when (cfg.radio) {
                        Radio.WIFI -> "1,6,11 or 1-13"
                        Radio.ITS -> "180, or 172-184"
                        else -> "11-26"
                    },
                )
            },
            isError = error != null,
            supportingText = (error ?: hint)?.let { { Text(it) } },
            modifier = Modifier.fillMaxWidth(),
        )
    }
    OutlinedTextField(
        value = cfg.name,
        onValueChange = { Settings.setEsp(mac, cfg.copy(name = it.replace(Regex("[,:\" ]"), ""))) },
        enabled = editable,
        singleLine = true,
        label = { Text("Source name in Kismet (empty: automatic)") },
        modifier = Modifier.fillMaxWidth(),
    )
    if (!editable) {
        Text("Turn the board off to change its channels or its name.", style = MaterialTheme.typography.bodySmall)
    }
}

/** The presets of a dongle's card: rtl_433's bands, and the app's own decoders (RtlPresets). */
private val RTL_PRESETS: List<RtlPreset> = RtlPresets.ALL

/** Tuner gains to choose from: auto is the tuner's own, which overloaded an R820T in the tests. */
private val RTL_GAINS = listOf("auto" to "Auto", "20" to "20 dB", "30" to "30 dB", "40" to "40 dB", "49.6" to "49.6 dB")

/**
 * One dongle: on or off, and what it does: rtl_433 on a preset or a custom frequency, or one of
 * the app's decoders (ADS-B, UAT, radiosondes). While the capture runs, a change is applied at
 * once: that dongle's source restarts on it, the others go on undisturbed.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun RtlControls(serial: String, cfg: RtlConfig, running: Boolean) {
    val ctx = LocalContext.current
    fun save(c: RtlConfig) {
        Settings.setRtl(serial, c)
        CaptureService.restartSource(ctx, DeviceKind.RTL, serial)
    }
    val mode = cfg.rtlMode
    val hz = RtlSource.parseHz(cfg.frequency)
    val windows = if (mode == RtlMode.RADIOSONDE) RtlPresets.windows(cfg.frequency) else null
    Row(verticalAlignment = Alignment.CenterVertically) {
        Switch(checked = cfg.enabled, onCheckedChange = { save(cfg.copy(enabled = it)) })
        Spacer(Modifier.width(8.dp))
        Text(if (!cfg.enabled) "Off" else mode.label)
    }
    if (!cfg.enabled) return

    val preset = RtlPresets.of(cfg)
    var custom by remember(serial) { mutableStateOf(preset == null) }
    Text("Frequency", style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for (p in RTL_PRESETS) {
            FilterChip(
                selected = !custom && preset == p,
                onClick = {
                    custom = false
                    if (preset != p) save(RtlPresets.apply(cfg, p))
                },
                label = { Text(p.label) },
            )
        }
        FilterChip(selected = custom, onClick = { custom = true }, label = { Text("Custom") })
    }
    if (custom) {
        var text by remember(serial) { mutableStateOf(if (mode == RtlMode.RADIOSONDE) "" else cfg.frequency) }
        val parsed = RtlSource.parseHz(text)
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedTextField(
                value = text,
                onValueChange = { text = it.trim() },
                singleLine = true,
                label = { Text("Custom frequency (rtl_433)") },
                placeholder = { Text("e.g. 303.875M, 868.95MHz") },
                isError = text.isNotEmpty() && parsed == null,
                supportingText = {
                    Text(
                        if (parsed != null) String.format(Locale.US, "%.6f MHz", parsed / 1e6)
                        else "a number with k, M or G, or in Hz; 1 MHz to 6 GHz",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.weight(1f),
            )
            // A custom frequency is rtl_433's, but 1090 MHz, which has always meant ADS-B
            val next = parsed?.let { cfg.withMode(RtlMode.forFrequency(it), text) }
            Button(enabled = next != null && (parsed != hz || next.rtlMode != mode), onClick = { next?.let { save(it) } }) {
                Text(if (running) "Apply" else "Set")
            }
        }
    }
    val later = if (running) "" else " (from the next start)"
    val valid = if (mode == RtlMode.RADIOSONDE) windows != null else hz != null
    Text(
        when {
            !valid -> "The frequency '${cfg.frequency}' is not valid"
            mode == RtlMode.ADSB -> "Set: 1090 MHz, ADS-B: aircraft, as Kismet's rtladsb source$later"
            mode == RtlMode.UAT978 ->
                "Set: 978 MHz, UAT: aircraft, as Kismet's rtladsb source$later. UAT is flown in the US only; downlink only, " +
                    "no FIS-B. Kismet shows them once its ADS-B phy is extended for UAT."
            mode == RtlMode.RADIOSONDE ->
                "Set: radiosondes, windows ${windows!!.joinToString(" and ") { RtlPresets.mhz(it) }} MHz at 2.4 MS/s, " +
                    "as an rtl433 source$later. Kismet shows them once it has the RADIOSONDE phy" +
                    if (cfg.rfsensor) "; meanwhile also as rtl_433 sensors (RFSENSOR)." else "."
            else -> String.format(Locale.US, "Set: %.3f MHz", hz!! / 1e6) + later
        },
        style = MaterialTheme.typography.bodySmall,
        color = if (valid) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error,
    )

    // The tuner gain, applied at once like the frequency. The card's status shows the signal level
    // and says when the gain makes it clip or leaves it too weak.
    Text("Gain", style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for ((value, label) in RTL_GAINS) {
            val selected = if (value == "auto") cfg.gainDb == null else cfg.gainDb == value.toDouble()
            FilterChip(
                selected = selected,
                onClick = { if (!selected) save(cfg.copy(gain = value)) },
                label = { Text(label) },
            )
        }
    }
    gainHint(mode)?.let { Text(it, style = MaterialTheme.typography.bodySmall) }

    var more by remember(serial) { mutableStateOf(false) }
    TextButton(onClick = { more = !more }) { Text(if (more) "Fewer options" else "More options") }
    if (more) {
        if (mode == RtlMode.RTL433) {
            OutlinedTextField(
                value = cfg.sampleRate,
                onValueChange = { Settings.setRtl(serial, cfg.copy(sampleRate = it.trim())) },
                enabled = !running,
                singleLine = true,
                label = { Text("Sample rate (rtl_433 -s)") },
                modifier = Modifier.fillMaxWidth(),
            )
        }
        if (mode == RtlMode.RADIOSONDE) {
            var text by remember(serial) { mutableStateOf(cfg.frequency) }
            val parsed = RtlPresets.windows(text)
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.replace(" ", "")
                    if (RtlPresets.windows(text) != null) Settings.setRtl(serial, cfg.copy(frequency = text))
                },
                enabled = !running,
                singleLine = true,
                label = { Text("Windows' centres, 2.4 MHz wide each") },
                placeholder = { Text(RtlPresets.SONDE_WINDOWS) },
                isError = parsed == null,
                supportingText = {
                    Text(
                        if (parsed == null) "frequencies with k, M or G, separated by commas, each 395-411 MHz; at most 8"
                        else "Each window covers its centre +-0.95 MHz; the preset's two, 401.99-405.80 MHz. kr-sonde moves " +
                            "on when a window has no sonde, and stays while it decodes one: sondes in two windows at once need " +
                            "two dongles, one window each. 403.20 MHz is never scanned (the dongle's own spur)",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.fillMaxWidth(),
            )
            Row(verticalAlignment = Alignment.CenterVertically) {
                Switch(checked = cfg.rfsensor, enabled = !running, onCheckedChange = { Settings.setRtl(serial, cfg.copy(rfsensor = it)) })
                Spacer(Modifier.width(8.dp))
                Text(
                    "Also as rtl_433 sensors (RFSENSOR), for a Kismet without the RADIOSONDE phy: name, temperature and humidity, at the phone's position",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }
        OutlinedTextField(
            value = cfg.extraArgs,
            onValueChange = { Settings.setRtl(serial, cfg.copy(extraArgs = it)) },
            enabled = !running,
            singleLine = true,
            label = {
                Text(
                    when (mode) {
                        RtlMode.RTL433 -> "More rtl_433 options, e.g. -p 12 -R 40"
                        RtlMode.RADIOSONDE -> "Frequency correction and kr-sonde's options, e.g. -p 12 --snr 8"
                        else -> "Frequency correction, e.g. -p 12"
                    },
                )
            },
            modifier = Modifier.fillMaxWidth(),
        )
        Text(
            when (mode) {
                RtlMode.RTL433 -> "Options here come after the app's, so a -g here wins over the gain above; each mode keeps its own. "
                RtlMode.ADSB -> "ADS-B runs at 2 MS/s; -p corrects the frequency in ppm. "
                RtlMode.UAT978 -> "UAT runs at 2.083 MS/s; -p corrects the frequency in ppm. "
                RtlMode.RADIOSONDE ->
                    "Radiosondes run at 2.4 MS/s, up to 4 at once in a window; -p corrects the frequency in ppm, -T powers the " +
                        "bias-T (off again when the dongle stops); --snr, --dwell, --max-channels, --timeout and --never (added to " +
                        "403.20 MHz) go to kr-sonde. Each mode keeps its own options. "
            } + (if (running) "Stop the capture to change these." else ""),
            style = MaterialTheme.typography.bodySmall,
        )
        if (BuildConfig.DEBUG) {
            // A recording in place of the dongle: tests with nothing on the air
            OutlinedTextField(
                value = cfg.playback,
                onValueChange = { Settings.setRtl(serial, cfg.copy(playback = it.trim())) },
                enabled = !running,
                singleLine = true,
                label = { Text("Play back an I/Q recording instead (debug)") },
                placeholder = { Text("a .cu8 file") },
                supportingText = {
                    val rate = if (mode == RtlMode.RTL433) "the sample rate above" else String.format(Locale.US, "%.6f MS/s", mode.sampleRate / 1e6)
                    Text("8-bit I/Q at $rate, a path or a name in ${ctx.getExternalFilesDir(null)?.path ?: "the app's files"}; empty: the dongle")
                },
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }
}

/** What gain suits a decoder, under its chips; null for rtl_433, whose level line says enough. */
private fun gainHint(mode: RtlMode): String? = when (mode) {
    RtlMode.RTL433 -> null
    RtlMode.ADSB -> "Aircraft are strong near an airport and weak far off: 40 dB, or 49.6 with a 1090 MHz antenna outdoors."
    RtlMode.UAT978 -> "Start at 40 dB; a 978 MHz antenna matters only where UAT is flown (the US)."
    RtlMode.RADIOSONDE -> "Sondes are weak and far off: 40 or 49.6 dB; the 433 MHz whip does. Lower it if the level line says it clips."
}

@Composable
private fun StatusLines(s: SourceStatus) {
    Column {
        Text("Kismet: ${s.kismet}", style = MaterialTheme.typography.bodySmall)
        if (s.device.isNotEmpty()) Text(s.device, style = MaterialTheme.typography.bodySmall)
        if (s.warning.isNotEmpty()) Text(s.warning, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        val age = if (s.lastPacketAt > 0) " · last ${(System.currentTimeMillis() - s.lastPacketAt) / 1000}s ago" else ""
        val ch = if (s.channel.isNotEmpty()) "channel ${s.channel} · " else ""
        val drops = if (s.dropped > 0) " · ${s.dropped} dropped (slow uplink)" else ""
        Text("$ch${s.packets} packets$age$drops", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary)
    }
}
