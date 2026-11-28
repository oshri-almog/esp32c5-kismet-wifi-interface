package io.github.oshrialmog.kismetremote.ui

import android.content.ClipData
import android.content.ClipboardManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.oshrialmog.kismetremote.AppLog

@Composable
fun LogScreen(modifier: Modifier) {
    val ctx = LocalContext.current
    val lines by AppLog.flow.collectAsState()
    Column(modifier.fillMaxWidth()) {
        Row(Modifier.padding(16.dp, 8.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            OutlinedButton(onClick = {
                val cm = ctx.getSystemService(ClipboardManager::class.java)
                cm.setPrimaryClip(ClipData.newPlainText("Kismet Remote log", lines.joinToString("\n")))
            }) { Text("Copy") }
            OutlinedButton(onClick = { AppLog.clear() }) { Text("Clear") }
        }
        LazyColumn(Modifier.fillMaxWidth(), contentPadding = PaddingValues(horizontal = 12.dp), reverseLayout = true) {
            items(lines.asReversed()) { line ->
                Text(
                    line.toString(),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    color = when (line.level) {
                        'E' -> MaterialTheme.colorScheme.error
                        'W' -> MaterialTheme.colorScheme.tertiary
                        else -> MaterialTheme.colorScheme.onBackground
                    },
                    modifier = Modifier.padding(vertical = 1.dp),
                )
            }
        }
    }
}
