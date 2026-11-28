package io.github.oshrialmog.kismetremote.ui

import android.annotation.SuppressLint
import android.content.Intent
import android.net.Uri
import android.os.PowerManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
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
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import io.github.oshrialmog.kismetremote.BuildConfig
import io.github.oshrialmog.kismetremote.Licences
import io.github.oshrialmog.kismetremote.Settings
import io.github.oshrialmog.kismetremote.source.CaptureState

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("BatteryLife")
@Composable
fun SettingsScreen(modifier: Modifier) {
    val ctx = LocalContext.current
    val s by Settings.app.collectAsState()
    val running by CaptureState.running.collectAsState()
    Column(
        modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Text("Kismet server", style = MaterialTheme.typography.titleMedium)
        if (running) Text("Changes apply from the next start of the capture.", style = MaterialTheme.typography.bodySmall)
        OutlinedTextField(
            s.host, { Settings.update(s.copy(host = it.trim())) }, singleLine = true,
            label = { Text("Address (IP or name)") }, placeholder = { Text("192.168.1.50 or a Tailscale address") },
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri), modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            if (s.port > 0) s.port.toString() else "", { t -> Settings.update(s.copy(port = t.filter(Char::isDigit).take(5).toIntOrNull() ?: 0)) },
            singleLine = true, label = { Text("Web port") }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
            modifier = Modifier.fillMaxWidth(),
        )
        Row(verticalAlignment = Alignment.CenterVertically) {
            Switch(s.tls, { Settings.update(s.copy(tls = it)) })
            Text("  TLS (wss://), for a Kismet behind an HTTPS proxy")
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(s.auth == "apikey", { Settings.update(s.copy(auth = "apikey")) }, label = { Text("API key") })
            FilterChip(s.auth == "login", { Settings.update(s.copy(auth = "login")) }, label = { Text("Web login") })
        }
        if (s.auth == "apikey") {
            OutlinedTextField(
                s.apiKey, { Settings.update(s.copy(apiKey = it.trim())) }, singleLine = true,
                label = { Text("API key with the datasource role") }, visualTransformation = PasswordVisualTransformation(),
                modifier = Modifier.fillMaxWidth(),
            )
        } else {
            OutlinedTextField(s.user, { Settings.update(s.copy(user = it)) }, singleLine = true, label = { Text("User") }, modifier = Modifier.fillMaxWidth())
            OutlinedTextField(
                s.password, { Settings.update(s.copy(password = it)) }, singleLine = true, label = { Text("Password") },
                visualTransformation = PasswordVisualTransformation(), modifier = Modifier.fillMaxWidth(),
            )
        }

        Text("This phone", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 8.dp))
        OutlinedTextField(
            s.nodeName, { Settings.update(s.copy(nodeName = it.lowercase().replace(Regex("[^a-z0-9-]"), ""))) }, singleLine = true,
            label = { Text("Node name, which starts each source's name") }, modifier = Modifier.fillMaxWidth(),
        )
        Row(verticalAlignment = Alignment.CenterVertically) {
            Switch(s.useGps, { Settings.update(s.copy(useGps = it)) })
            Text("  Send the phone's GPS position with every packet")
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Switch(s.debugLog, { Settings.update(s.copy(debugLog = it)) })
            Text("  Debug lines in the log")
        }
        val pm = ctx.getSystemService(PowerManager::class.java)
        if (!pm.isIgnoringBatteryOptimizations(ctx.packageName)) {
            Text(
                "Android may stop the capture to save battery. Let the app run without battery optimisation:",
                style = MaterialTheme.typography.bodySmall,
            )
            OutlinedButton(onClick = {
                ctx.startActivity(
                    Intent(android.provider.Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}")),
                )
            }) { Text("Allow background running") }
        }
        Text("Version ${BuildConfig.VERSION_NAME}", style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 12.dp))
        Text(
            "Capture only on networks and devices you own or are authorised to test.",
            style = MaterialTheme.typography.bodySmall,
        )

        // The licence notice and texts the APK carries (assets/licenses), with where the source is
        Text("Licences", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 8.dp))
        Text(Licences.SUMMARY, style = MaterialTheme.typography.bodySmall)
        val names = remember { Licences.names(ctx) }
        var shown by remember { mutableStateOf<String?>(null) }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for (n in names) OutlinedButton(onClick = { shown = n }) { Text(Licences.title(n)) }
        }
        if (names.isEmpty()) Text("This build carries no licence files.", style = MaterialTheme.typography.bodySmall)
        shown?.let { name ->
            val text = remember(name) { runCatching { Licences.read(ctx, name) }.getOrElse { "cannot read $name: ${it.message}" } }
            AlertDialog(
                onDismissRequest = { shown = null },
                confirmButton = { TextButton(onClick = { shown = null }) { Text("Close") } },
                title = { Text(Licences.title(name)) },
                text = {
                    Column(Modifier.verticalScroll(rememberScrollState())) {
                        Text(text, style = MaterialTheme.typography.bodySmall)
                    }
                },
            )
        }
    }
}
