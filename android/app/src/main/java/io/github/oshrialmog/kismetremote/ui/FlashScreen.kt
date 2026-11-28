package io.github.oshrialmog.kismetremote.ui

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.selectable
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.FilterChip
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import io.github.oshrialmog.kismetremote.flash.Chip
import io.github.oshrialmog.kismetremote.flash.Firmware
import io.github.oshrialmog.kismetremote.flash.FirmwareImage
import io.github.oshrialmog.kismetremote.flash.FirmwareSet
import io.github.oshrialmog.kismetremote.flash.Flasher
import io.github.oshrialmog.kismetremote.Settings
import io.github.oshrialmog.kismetremote.source.CaptureState
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.IOException

private enum class Source { BUNDLED, ONLINE, FILE }

@Composable
fun FlashScreen(modifier: Modifier) {
    val ctx = LocalContext.current
    val capturing by CaptureState.running.collectAsState()
    val espConfigs by Settings.esp.collectAsState()
    val held by CaptureState.held.collectAsState()
    // A board the capture holds (until its source has let it go, not just until its switch is
    // turned off), or will take again as soon as the flasher's reset brings it back: one switched
    // on while the capture runs. The flasher also waits for the capture to let the board go.
    fun busy(mac: String?) = mac != null && ("esp:$mac" in held || (capturing && (espConfigs[mac]?.enabled ?: true)))
    val st by Flasher.state.collectAsState()
    val boards = rememberDevices().filter { it.kind == DeviceKind.ESP }
    var board by rememberSaveable { mutableStateOf<String?>(null) }
    var source by rememberSaveable { mutableStateOf(Source.BUNDLED) }
    var url by rememberSaveable { mutableStateOf(Firmware.DEFAULT_MANIFEST_URL) }
    var fileUri by rememberSaveable { mutableStateOf<String?>(null) }
    var fileOffset by rememberSaveable { mutableStateOf("0x0") }
    var prepareWifi by rememberSaveable { mutableStateOf(true) }
    var bundled by remember { mutableStateOf<FirmwareSet?>(null) }
    LaunchedEffect(Unit) {
        bundled = withContext(Dispatchers.IO) { try { Firmware.bundled(ctx) } catch (e: Exception) { null } }
        if (bundled == null && source == Source.BUNDLED) source = Source.ONLINE
    }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) fileUri = uri.toString()
    }
    if (board == null || boards.none { it.id == board }) board = boards.firstOrNull { it.hasPermission }?.id

    LazyColumn(modifier.fillMaxWidth(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item {
            Text("Flash the sniffer firmware", style = MaterialTheme.typography.titleMedium)
            Text(
                "Writes the firmware to an ESP32-C5 or ESP32-S3 board on the hub through its native USB port, " +
                    "as esptool does. Only on boards and networks you own or may test.",
                style = MaterialTheme.typography.bodySmall,
            )
            if (capturing) {
                Text(
                    "The capture is running and holds the boards that are switched on. Switch a board off on the Capture tab to flash it; the others go on.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.tertiary,
                )
            }
        }
        item { Text("Board", style = MaterialTheme.typography.titleSmall) }
        if (boards.isEmpty()) item { Text("No ESP32 board is plugged in.") }
        items(boards, key = { it.device?.deviceName ?: it.id }) { b ->
            Row(
                Modifier.fillMaxWidth().selectable(selected = board == b.id, enabled = b.hasPermission) { board = b.id },
                verticalAlignment = Alignment.CenterVertically,
            ) {
                RadioButton(selected = board == b.id, enabled = b.hasPermission, onClick = { board = b.id })
                Text(
                    when {
                        !b.hasPermission -> "${b.device?.deviceName} (needs permission)"
                        busy(b.id) -> "${b.id} (capturing)"
                        else -> b.id
                    },
                )
                if (!b.hasPermission) {
                    OutlinedButton(onClick = { b.device?.let { d -> Thread { UsbDevices.requestPermission(ctx, d) }.start() } }) { Text("Allow") }
                }
            }
        }
        item { Text("Firmware", style = MaterialTheme.typography.titleSmall) }
        item {
            Column {
                val b = bundled
                SourceRow(source == Source.BUNDLED, b != null, { source = Source.BUNDLED }) {
                    Text(if (b != null) "Bundled with the app: ${b.name} ${b.version} (${b.builds.keys.joinToString { it.label }})" else "Bundled with the app: none in this build")
                }
                SourceRow(source == Source.ONLINE, true, { source = Source.ONLINE }) { Text("The project's web flasher (download)") }
                if (source == Source.ONLINE) {
                    OutlinedTextField(url, { url = it.trim() }, singleLine = true, label = { Text("ESP Web Tools manifest") }, modifier = Modifier.fillMaxWidth())
                }
                SourceRow(source == Source.FILE, true, { source = Source.FILE }) { Text("A .bin file on the phone") }
                if (source == Source.FILE) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedButton(onClick = { pick.launch(arrayOf("application/octet-stream", "*/*")) }) { Text("Choose") }
                        Text(fileUri?.let { Uri.parse(it).lastPathSegment?.substringAfterLast('/') } ?: "no file", style = MaterialTheme.typography.bodySmall)
                    }
                    OutlinedTextField(fileOffset, { fileOffset = it.trim() }, singleLine = true, label = { Text("Offset (0x0 for a merged image)") }, modifier = Modifier.fillMaxWidth())
                    Text("The chip is read from the image's own header.", style = MaterialTheme.typography.bodySmall)
                }
            }
        }
        item {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(prepareWifi, { prepareWifi = it })
                Text("Switch the board to Wi-Fi first (a board flashed while on 802.15.4 can come back deaf to Wi-Fi)", style = MaterialTheme.typography.bodySmall)
            }
        }
        item {
            val ready = !busy(board) && !st.running && board != null
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedButton(enabled = ready, onClick = { Flasher.detect(ctx, board!!) }) { Text("Detect chip") }
                Button(enabled = ready && (source != Source.FILE || fileUri != null), onClick = {
                    val mac = board!!
                    val loader: () -> List<FirmwareImage> = when (source) {
                        Source.BUNDLED -> { { allBuilds(bundled ?: throw IOException("this build of the app has no bundled firmware")) } }
                        Source.ONLINE -> { { allBuilds(Firmware.online(url)) } }
                        Source.FILE -> {
                            val uri = Uri.parse(fileUri)
                            val off = parseOffset(fileOffset);
                            { listOf(Firmware.fromFile(ctx, uri, off ?: throw IOException("the offset '$fileOffset' is not a number"))) }
                        }
                    }
                    Flasher.flash(ctx, mac, loader, prepareWifi)
                }) { Text("Flash") }
            }
        }
        item {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(
                        when {
                            st.running -> "Working on ${st.board}"
                            st.ok == true -> "Done"
                            st.ok == false -> "Failed"
                            else -> "Idle"
                        },
                        style = MaterialTheme.typography.titleSmall,
                    )
                    if (st.running || st.progress > 0f) LinearProgressIndicator(progress = { st.progress }, modifier = Modifier.fillMaxWidth())
                    st.chip?.let { Text("Chip: ${it.label}") }
                    for (line in st.log.takeLast(12)) Text(line, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
                }
            }
        }
    }
}

@Composable
private fun SourceRow(selected: Boolean, enabled: Boolean, onSelect: () -> Unit, content: @Composable () -> Unit) {
    Row(Modifier.fillMaxWidth().selectable(selected = selected, enabled = enabled, onClick = onSelect), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = selected, enabled = enabled, onClick = onSelect)
        content()
    }
}

private fun parseOffset(text: String): Int? {
    val t = text.trim().lowercase()
    return if (t.startsWith("0x")) t.substring(2).toIntOrNull(16) else t.toIntOrNull()
}

/** Every build of a set, loaded: the flasher takes the one for the chip the ROM loader reports. */
private fun allBuilds(set: FirmwareSet): List<FirmwareImage> {
    if (set.builds.isEmpty()) throw IOException("${set.name} has no build for the ESP32-C5 or ESP32-S3")
    return set.builds.values.map { it() }
}
