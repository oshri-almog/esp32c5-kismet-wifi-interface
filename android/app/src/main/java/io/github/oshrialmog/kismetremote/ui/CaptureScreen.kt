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
import androidx.compose.runtime.LaunchedEffect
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
import io.github.oshrialmog.kismetremote.esp.Capabilities
import io.github.oshrialmog.kismetremote.esp.Channels
import io.github.oshrialmog.kismetremote.esp.HalowRegion
import io.github.oshrialmog.kismetremote.esp.HalowRegions
import io.github.oshrialmog.kismetremote.esp.NgvMode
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
 *
 * On V2X the card also has the board's 802.11bd (NGV) detector (Off, Candidates, All), applied at
 * once like the radio; greyed, and never sent, on a board the flasher found to be an S3.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun EspControls(mac: String, cfg: EspConfig, running: Boolean, status: SourceStatus?) {
    val ctx = LocalContext.current
    val flash by Flasher.state.collectAsState()
    // The flasher has the board: the capture may not take it back until it is done
    val flashing = flash.running && flash.board == mac
    val knownS3 = flash.board == mac && flash.chip == Chip.ESP32S3
    // What the board's firmware says it can do (its CAPS reply). Probed once while the board is idle;
    // null until then, or for firmware from before CAPS, in which case every radio is offered as
    // before. A board that is capturing is not probed (its capture holds the port).
    val allCaps by Capabilities.caps.collectAsState()
    val caps = allCaps[mac]
    val supported = caps?.radios
    val busy = running && cfg.enabled
    LaunchedEffect(mac, busy, flashing) {
        // A reflash can change what the board can do (e.g. a C5 reflashed to the sniffer, or a
        // board to/from HaLow), so drop its cached caps when flashing starts; the idle probe below
        // re-learns them once flashing ends (ensureProbed would otherwise skip a board it "knows").
        if (flashing) Capabilities.forget(mac)
        else if (!busy) Capabilities.ensureProbed(ctx, mac, false)
    }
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
        val choices = listOf("Wi-Fi" to Radio.WIFI, "BLE" to Radio.BTLE, "Zigbee" to Radio.ZIGBEE, "V2X" to Radio.ITS, "HaLow" to Radio.HALOW)
        for ((label, radio) in choices) {
            FilterChip(
                selected = cfg.radio == radio,
                // With CAPS known (firmware reports it), only the radios the board actually has are
                // offered: a plain ESP32-C5 has no HaLow; a HaLow MM6108 board does HaLow alone.
                // Without CAPS (old firmware) every radio is offered and the firmware's refusal is
                // the feedback, except V2X on a board the flasher found to be an S3. The board's
                // current radio always stays tappable, to switch away from it.
                enabled = !flashing && when {
                    supported != null -> radio in supported || cfg.radio == radio
                    else -> !(radio == Radio.ITS && knownS3 && cfg.radio != Radio.ITS)
                },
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
    if (caps != null) {
        val radioLabel = mapOf(Radio.WIFI to "Wi-Fi", Radio.BTLE to "BLE", Radio.ZIGBEE to "Zigbee", Radio.ITS to "V2X", Radio.HALOW to "HaLow")
        Text(
            "This board reports it captures ${caps.radios.sortedBy { it.ordinal }.joinToString(", ") { radioLabel[it] ?: it.label }}" +
                (caps.chip.takeIf { it.isNotBlank() }?.let { " ($it)" } ?: "") + ". The greyed radios need different firmware.",
            style = MaterialTheme.typography.bodySmall,
        )
    } else if (knownS3) {
        Text("The flasher found this board to be an ESP32-S3, which has no 5 GHz radio: no V2X.", style = MaterialTheme.typography.bodySmall)
    }
    if (cfg.radio == Radio.ITS) {
        Text(
            "V2X receives ITS-G5 (802.11p, 5.9 GHz) and never transmits. It needs an ESP32-C5 with current firmware.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
    if (cfg.radio == Radio.ITS) {
        // The firmware's 802.11bd (NGV) detector, applied at once like the radio (the source
        // restarts, and its START asks for it). An ESP32-S3 has no V2X, so nothing to detect with.
        Text("802.11bd (NGV) detector", style = MaterialTheme.typography.labelLarge)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for (mode in NgvMode.entries) {
                FilterChip(
                    selected = cfg.ngv == mode,
                    enabled = !flashing && !knownS3,
                    onClick = { if (cfg.ngv != mode) apply(cfg.copy(ngv = mode)) },
                    label = { Text(mode.label) },
                )
            }
        }
        Text(
            when (cfg.ngv) {
                NgvMode.OFF -> "Off: only frames the board decodes go to Kismet."
                NgvMode.CAND ->
                    "Candidates: also the frames heard with errors at 3 Mb/s, at least 7 octets long, that may start an " +
                        "802.11bd PPDU; Kismet's ITSG5 phy tells them by their first octets."
                NgvMode.ALL -> "All: every frame heard with errors, and metadata-only records, for tests; more traffic."
            },
            style = MaterialTheme.typography.bodySmall,
        )
    }
    val editable = !running || !cfg.enabled
    if (cfg.radio == Radio.HALOW) {
        val region = cfg.region
        // The regions the board's firmware regdb exposes (CAPS); older firmware reports none, so
        // offer them all and let the board accept or ignore. ALL is always in the firmware list.
        val regions = caps?.regions?.takeIf { it.isNotEmpty() } ?: HalowRegion.entries.toList()
        // Region picker: each regulatory region has its own S1G channel plan (different centre
        // frequencies and widths), so the channel numbers below belong to the chosen region.
        Text("Regulatory region", style = MaterialTheme.typography.labelLarge)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for (r in regions) {
                FilterChip(
                    selected = region == r,
                    enabled = editable,
                    // A new region renumbers the plan, so clear the channel set back to its default.
                    onClick = { if (region != r) Settings.setEsp(mac, cfg.copy(region = r, channels = "")) },
                    label = { Text(r.code) },
                )
            }
        }
        if (region == HalowRegion.ALL) {
            Text(
                "All regions: the board sweeps every channel of every region " +
                    "(${HalowRegions.numbers(HalowRegion.ALL).size} in all) by frequency. Kismet lists them for " +
                    "hop/lock; the bandwidth and channel pickers do not apply.",
                style = MaterialTheme.typography.bodySmall,
            )
        } else {
            // Bandwidth picker: within the region each S1G width has its own channel set (8 MHz is
            // the default scan set where the region has one; narrower widths are wider sets; "All" =
            // every channel of the region). Picking one fills the channel field below (explicit
            // numbers), which the board scans and Kismet lists for hop/lock.
            Text("Channel bandwidth to scan", style = MaterialTheme.typography.labelLarge)
            val current = runCatching { Channels.parseSpec(cfg.channels, Radio.HALOW) }.getOrNull()
                ?: HalowRegions.defaultNumbers(region)
            val regionNums = HalowRegions.numbers(region).toSet()
            val currentBw = when {
                current.toSet() == regionNums -> 0  // every channel of the region
                current.isNotEmpty() &&
                    current.all { HalowRegions.bandwidthOf(region, it) == HalowRegions.bandwidthOf(region, current.first()) } ->
                    HalowRegions.bandwidthOf(region, current.first()) ?: -1
                else -> -1  // a custom mix of widths, or numbers from another region: no single chip
            }
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                for (bw in HalowRegions.bandwidths(region).sortedDescending() + 0) {
                    FilterChip(
                        selected = currentBw == bw,
                        enabled = editable,
                        onClick = {
                            val set = if (bw == 0) HalowRegions.numbers(region)
                            else HalowRegions.channelsOfBandwidth(region, bw).map { it.number }
                            Settings.setEsp(mac, cfg.copy(channels = Channels.formatSpec(set, Radio.HALOW)))
                        },
                        label = { Text(if (bw == 0) "All" else "$bw MHz") },
                    )
                }
            }
        }
    }
    // No channel field for BLE, nor for HaLow "All regions" (the board sweeps the whole union itself).
    if (cfg.radio != Radio.BTLE && !(cfg.radio == Radio.HALOW && cfg.region == HalowRegion.ALL)) {
        val error = cfg.channels.takeIf { it.isNotBlank() }?.let {
            try {
                Channels.parseSpec(it, cfg.radio); null
            } catch (e: IllegalArgumentException) {
                e.message
            }
        }
        val its = cfg.radio == Radio.ITS
        val halow = cfg.radio == Radio.HALOW
        // On V2X an empty field is the control channel alone; on HaLow it is the region's default
        // set; on the others it is every channel (Channels.offered).
        val hint = when {
            its -> "The even channels 172 to 184 (5860 to 5920 MHz); 180 is the control channel"
            halow -> "${cfg.region.label} S1G channel numbers (the number fixes the width in this region)"
            else -> null
        }
        val label = when {
            its -> "Channels Kismet hops (empty: 180 alone)"
            halow -> "Channels the board scans (empty: ${cfg.region.code} default set)"
            else -> "Channels Kismet hops (empty: all)"
        }
        OutlinedTextField(
            value = cfg.channels,
            onValueChange = { Settings.setEsp(mac, cfg.copy(channels = it.replace(" ", ""))) },
            enabled = editable,
            singleLine = true,
            label = { Text(label) },
            placeholder = {
                Text(
                    when (cfg.radio) {
                        Radio.WIFI -> "1,6,11 or 1-13"
                        Radio.ITS -> "180, or 172-184"
                        Radio.HALOW -> HalowRegions.defaultNumbers(cfg.region).joinToString(",")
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
 * the app's decoders (ADS-B, UAT, radiosondes, the FLARM band, VDL2, ACARS, HFDL, Iridium, Inmarsat
 * Aero). While the capture runs, a change is applied at once: that dongle's source restarts on
 * it, the others go on undisturbed.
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
    val channels = if (mode.airband) RtlPresets.channels(mode, cfg.frequency) else null
    val centre = channels?.let { RtlPresets.centre(mode, it) }
    val flarm = if (mode == RtlMode.FLARM) RtlPresets.flarmChannels(cfg.frequency) else null
    val flarmCentre = flarm?.let { RtlPresets.flarmCentre(it) }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Switch(checked = cfg.enabled, onCheckedChange = { save(cfg.copy(enabled = it)) })
        Spacer(Modifier.width(8.dp))
        Text(if (!cfg.enabled) "Off" else mode.label)
    }
    if (!cfg.enabled) return

    val preset = RtlPresets.of(cfg)
    // "Custom" is rtl_433's frequency; a datalink mode's own channels, and an HFDL or Inmarsat
    // Aero centre of the user's, are set under More options, and leave no chip selected. Anew when
    // the dongle goes to or from a custom frequency (the FLARM band's own channels included, which
    // are set under More options), so that Custom shows it
    val ownCentre = mode == RtlMode.HFDL || mode == RtlMode.AERO
    var custom by remember(serial, preset == null) { mutableStateOf(preset == null && !mode.airband && !ownCentre) }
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
        if (mode == RtlMode.FLARM && preset == null) {
            Text(
                "The FLARM band on channels of your own (More options). A frequency here moves the dongle to rtl_433.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
        var text by remember(serial) { mutableStateOf(if (mode == RtlMode.RADIOSONDE || mode == RtlMode.FLARM || mode.airband) "" else cfg.frequency) }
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
    val hfdlCentre = if (mode == RtlMode.HFDL) RtlPresets.hfdlCentre(cfg.frequency) else null
    val valid = when {
        mode == RtlMode.RADIOSONDE -> windows != null
        mode.airband -> centre != null
        mode == RtlMode.FLARM -> flarmCentre != null
        mode == RtlMode.HFDL -> hfdlCentre != null
        mode == RtlMode.AERO -> hz != null && hz in RtlPresets.AERO_CENTRES
        else -> hz != null
    }
    Text(
        when {
            !valid -> "The frequency '${cfg.frequency}' is not valid"
            mode == RtlMode.ADSB -> "Set: 1090 MHz, ADS-B: aircraft, as Kismet's rtladsb source$later"
            mode == RtlMode.UAT978 ->
                "Set: 978 MHz, UAT: aircraft, as Kismet's rtladsb source$later. UAT is flown in the US only; downlink only, " +
                    "no FIS-B. Kismet shows them with this project's ADS-B extension."
            mode == RtlMode.FLARM ->
                "Set: FLARM/OGN/ADS-L on ${flarm!!.joinToString(", ") { RtlPresets.mhz(it) }} MHz (the dongle on " +
                    "${RtlPresets.mhz(flarmCentre!!)} MHz at 2 MS/s), as Kismet's rtladsb source$later. Identities and positions " +
                    "only: FLARM's positions are encrypted and are never decoded; NoTrack and encrypted packets are not sent. " +
                    "Kismet shows them with this project's ADS-B extension."
            mode == RtlMode.IRIDIUM ->
                String.format(Locale.US, "Set: Iridium, %.3f MHz +-1.2 MHz at 2.4 MS/s, as Kismet's rtladsb source", hz!! / 1e6) + later +
                    ". Aircraft's ACARS over Iridium (registration, flight, label: never the text) and the satellites and " +
                    "their beams; never voice, pager messages, SBD data or a handset's identity. Kismet shows them with this " +
                    "project's ADS-B extension and IRIDIUM phy."
            mode == RtlMode.RADIOSONDE ->
                "Set: radiosondes, windows ${windows!!.joinToString(" and ") { RtlPresets.mhz(it) }} MHz at 2.4 MS/s, " +
                    "as an rtl433 source$later. Kismet shows them once it has the RADIOSONDE phy" +
                    if (cfg.rfsensor) "; meanwhile also as rtl_433 sensors (RFSENSOR)." else "."
            mode.airband ->
                "Set: ${if (mode == RtlMode.VDL2) "VDL2" else "ACARS"} on ${channels!!.joinToString(", ") { RtlPresets.mhz(it) }} MHz, " +
                    "the dongle on ${RtlPresets.mhz(centre!!)} MHz at ${String.format(Locale.US, "%.3f", mode.sampleRate / 1e6)} MS/s, " +
                    "as Kismet's rtladsb source$later. Registrations, flights, labels and the positions aircraft report; never " +
                    "the messages' text. Kismet shows them with this project's ADS-B extension."
            mode == RtlMode.HFDL ->
                String.format(Locale.US, "Set: HFDL, %.0f kHz +-115 kHz at 250 kS/s, as Kismet's rtladsb source", hfdlCentre!! / 1e3) +
                    "$later. Aircraft and ground stations: identifiers, reported positions and levels only, never message " +
                    "text. HF needs an RTL-SDR Blog V4, or a Blog V3 (direct sampling, Q branch). Kismet shows them with this project's ADS-B extension."
            mode == RtlMode.AERO ->
                "Set: Inmarsat Aero, ${RtlPresets.mhz(hz!!)} MHz at 1.536 MS/s, as Kismet's rtladsb source$later: the AES ID " +
                    "(the aircraft's ICAO address), registration and ACARS label of what ground stations send aircraft, never a " +
                    "message's text. Needs an L-band antenna with an LNA (-T powers it). Kismet shows them with this " +
                    "project's ADS-B extension."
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
        if (mode.airband) {
            // follows a preset tapped meanwhile; what is typed is saved as it is, once valid
            var text by remember(serial, cfg.frequency) { mutableStateOf(cfg.frequency) }
            val parsed = RtlPresets.channels(mode, text)
            val mid = parsed?.let { RtlPresets.centre(mode, it) }
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.replace(" ", "")
                    if (RtlPresets.channels(mode, text)?.let { c -> RtlPresets.centre(mode, c) } != null) {
                        Settings.setRtl(serial, cfg.copy(frequency = text))
                    }
                },
                enabled = !running,
                singleLine = true,
                label = { Text("Channels") },
                placeholder = { Text(if (mode == RtlMode.VDL2) RtlPresets.VDL2_EUROPE else RtlPresets.ACARS_EUROPE) },
                isError = mid == null,
                supportingText = {
                    Text(
                        if (mid == null) "frequencies with k, M or G, separated by commas, in 118-137 MHz on the 5 kHz grid, at " +
                            "most ${RtlPresets.MAX_CHANNELS}, within ${RtlPresets.mhz(2 * RtlPresets.reach(mode))} MHz of each other"
                        else "The dongle goes to ${RtlPresets.mhz(mid)} MHz, between them and off each one's DC spike",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.fillMaxWidth(),
            )
        }
        if (mode == RtlMode.FLARM) {
            // anew when the frequency changes elsewhere (a preset chip), not to edit a stale list
            var text by remember(serial, cfg.frequency) { mutableStateOf(cfg.frequency) }
            val parsed = RtlPresets.flarmChannels(text)
            val centre = parsed?.let { RtlPresets.flarmCentre(it) }
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.replace(" ", "")
                    val ch = RtlPresets.flarmChannels(text)
                    if (ch != null && RtlPresets.flarmCentre(ch) != null) Settings.setRtl(serial, cfg.copy(frequency = text))
                },
                enabled = !running,
                singleLine = true,
                label = { Text("Channels, decoded at once") },
                placeholder = { Text(RtlPresets.FLARM_EUROPE) },
                isError = centre == null,
                supportingText = {
                    Text(
                        if (centre == null) "frequencies with k or M, whole kHz, separated by commas, in 863-870 or 902-928 MHz; " +
                            "at most 4, 0.2-1.6 MHz apart"
                        else "The dongle tunes to ${RtlPresets.mhz(centre)} MHz and decodes each channel: ADS-L, OGN and FLARM on " +
                            "every channel; 869.4-869.65 MHz as ADS-L's O-band low rate (869.525 MHz)",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.fillMaxWidth(),
            )
        }
        if (mode == RtlMode.HFDL) {
            var text by remember(serial, cfg.frequency) { mutableStateOf(cfg.frequency) }
            val parsed = RtlPresets.hfdlCentre(text)
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.trim()
                    if (RtlPresets.hfdlCentre(text) != null) Settings.setRtl(serial, cfg.copy(frequency = text))
                },
                enabled = !running,
                singleLine = true,
                label = { Text("Window's centre, 250 kHz wide") },
                placeholder = { Text(RtlPresets.HFDL_FREQUENCY) },
                isError = parsed == null,
                supportingText = {
                    Text(
                        if (parsed == null) "a frequency with k or M, 2.8-22.2 MHz"
                        else "dumphfdl decodes every HFDL frequency within +-115 kHz of it at once. Other bands: " +
                            RtlPresets.HFDL_BANDS.joinToString(", ") { "${it.first} ${it.second}" } +
                            ". Which carries traffic depends on the time of day",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.fillMaxWidth(),
            )
        }
        if (mode == RtlMode.AERO) {
            var text by remember(serial, cfg.frequency) { mutableStateOf(cfg.frequency) }
            val parsed = RtlSource.parseHz(text)?.takeIf { it in RtlPresets.AERO_CENTRES }
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.trim()
                    if (RtlSource.parseHz(text)?.takeIf { f -> f in RtlPresets.AERO_CENTRES } != null) Settings.setRtl(serial, cfg.copy(frequency = text))
                },
                enabled = !running,
                singleLine = true,
                label = { Text("Centre, 1.536 MHz wide") },
                placeholder = { Text(RtlPresets.AERO_FREQUENCY) },
                isError = parsed == null,
                supportingText = {
                    Text(
                        if (parsed == null) "a frequency with k, M or G, 1525-1559 MHz"
                        else "The preset's 1545.6 MHz holds every channel of Alphasat (25E); kr-aero's --channels gives another " +
                            "satellite's plan, within about +-680 kHz of this centre (kr-aero says when one is not)",
                    )
                },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
                modifier = Modifier.fillMaxWidth(),
            )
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
                        RtlMode.VDL2, RtlMode.ACARS -> "Frequency correction and bias-T, e.g. -p 12 -T"
                        RtlMode.IRIDIUM -> "Frequency correction and iridium-sniffer's threshold, e.g. -p 12 -d 18"
                        RtlMode.AERO -> "Bias-T, frequency correction and kr-aero's options, e.g. -T --search 5000"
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
                RtlMode.FLARM -> "The FLARM band runs at 2 MS/s; -p corrects the frequency in ppm. "
                RtlMode.RADIOSONDE ->
                    "Radiosondes run at 2.4 MS/s, up to 4 at once in a window; -p corrects the frequency in ppm, -T powers the " +
                        "bias-T (off again when the dongle stops); --snr, --dwell, --max-channels, --timeout and --never (added to " +
                        "403.20 MHz) go to kr-sonde. Each mode keeps its own options. "
                RtlMode.VDL2 ->
                    "VDL2 runs at 1.05 MS/s (dumpvdl2); -p corrects the frequency in ppm (each frame's skew is sent, to set it " +
                        "by), -T powers the bias-T for an LNA. "
                RtlMode.ACARS ->
                    "ACARS runs at 960 kS/s (acarsdec), on a dongle of its own; -p corrects the frequency in ppm, -T powers " +
                        "the bias-T for an LNA. "
                RtlMode.HFDL -> "HFDL runs at 250 kS/s; -p corrects the frequency in ppm. "
                RtlMode.IRIDIUM ->
                    "Iridium runs at 2.4 MS/s; -p corrects the frequency in ppm, -T powers the bias-T (an active antenna or " +
                        "LNA); -d <dB> (iridium-sniffer's burst threshold, 16 by default), --workers <n>, --no-simd and " +
                        "--no-gardner go to iridium-sniffer, and no other option is taken. Each mode keeps its own options. "
                RtlMode.AERO ->
                    "Inmarsat Aero runs at 1.536 MS/s; -T powers the bias-T for the antenna's LNA (off again when the dongle " +
                        "stops), -p corrects the frequency in ppm. kr-aero finds the dongle's error itself within --search Hz " +
                        "(3000; up to 50000), or takes --offset Hz; --channels HZ:BPS,... gives another plan, --no-10500 leaves " +
                        "the Aero-H channels out. Each mode keeps its own options. "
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
    RtlMode.FLARM -> "FLARM, OGN and ADS-L devices send at low power: 40 or 49.6 dB with an antenna for the band; lower it if the level line says it clips."
    RtlMode.RADIOSONDE -> "Sondes are weak and far off: 40 or 49.6 dB; the 433 MHz whip does. Lower it if the level line says it clips."
    RtlMode.VDL2, RtlMode.ACARS ->
        "An airband (118-137 MHz) antenna; 40 dB, lower near an airport or FM transmitters, which overload a dongle on this band."
    RtlMode.HFDL -> "HF needs a long wire or an HF antenna, not the whip; HF noise is strong: start at 30 dB and lower it if the level line says it clips."
    RtlMode.IRIDIUM -> "Iridium is weak on the ground: 49.6 dB, an L-band patch or GPS antenna that passes 1626 MHz, sky in view."
    RtlMode.AERO -> "Behind an active L-band antenna (its LNA on -T): 30-40 dB. Lower it if the level line says it clips."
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
