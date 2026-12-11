package com.kneepod.app.ui.me

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.GattConnection
import com.kneepod.app.ble.PodState
import com.kneepod.app.ui.batteryWords
import com.kneepod.app.ui.brand.BrandLogo
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.SecondaryButton
import com.kneepod.app.ui.components.StatusChip
import com.kneepod.app.ui.formatBytes
import com.kneepod.app.ui.podLetter
import com.kneepod.app.ui.podName
import com.kneepod.app.ui.podWords
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.Role

@Composable
fun MeScreen(
    container: AppContainer,
    onSetup: () -> Unit,
    onPodDetails: () -> Unit,
    onSyncDetails: () -> Unit,
    onLiveData: () -> Unit = {},
    onRecalibrate: () -> Unit = {},
    onPodUpdates: () -> Unit = {},
) {
    val prefs = container.prefs
    val pods by container.pods.pods.collectAsStateWithLifecycle()
    var name by remember { mutableStateOf(prefs.patientName) }
    var technical by remember { mutableStateOf(prefs.technicalDetails) }
    var sounds by remember { mutableStateOf(prefs.cueSounds) }
    val thighRecording = pods.getValue(Role.THIGH).status?.recording == true

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Column {
            Eyebrow("Me")
            Text(if (name.isBlank()) "Your space" else "Hi, $name", style = MaterialTheme.typography.headlineMedium,
                color = Brand.Ink, modifier = Modifier.padding(top = 6.dp))
        }

        Eyebrow("Your pods")
        for (role in Role.entries) {
            PodCard(pods.getValue(role), thighRecording, technical, onConnect = { container.pods.connectInBackground(role) })
        }
        PrimaryButton("Pods & updates", onClick = onPodUpdates, modifier = Modifier.fillMaxWidth())
        SecondaryButton("Recalibrate pods", onClick = onRecalibrate, modifier = Modifier.fillMaxWidth())
        SecondaryButton("Set up pods again", onClick = onSetup, modifier = Modifier.fillMaxWidth())

        Eyebrow("About you")
        ByCard {
            OutlinedTextField(
                value = name, onValueChange = { name = it; prefs.patientName = it },
                label = { Text("First name (for your greeting)") }, singleLine = true,
                keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Words),
                shape = RoundedCornerShape(16.dp), modifier = Modifier.fillMaxWidth(),
                colors = OutlinedTextFieldDefaults.colors(focusedBorderColor = Brand.Forest, unfocusedBorderColor = Brand.Line),
            )
        }

        Eyebrow("Settings")
        ByCard(padding = androidx.compose.foundation.layout.PaddingValues(horizontal = 20.dp, vertical = 8.dp)) {
            SwitchRow("Vibrate on each rep", "A gentle buzz when you finish a rep", sounds) { sounds = it; prefs.cueSounds = it }
            SwitchRow("Details for your physio or technician", "Shows the technical screens and numbers", technical) {
                technical = it; prefs.technicalDetails = it
            }
        }
        if (technical) {
            ByCard(padding = androidx.compose.foundation.layout.PaddingValues(horizontal = 8.dp, vertical = 4.dp)) {
                LinkRow("Live data (angles, sensors, battery)", onLiveData)
                LinkRow("Pod details (connection, pairing, log)", onPodDetails)
                LinkRow("Sync and Wi-Fi", onSyncDetails)
            }
        }

        ByCard(color = Brand.Sand, border = null) {
            BrandLogo(height = 30.dp)
            Text(
                "Brace Yourself helps you see how your knee moves. It is not a medical device and does not " +
                    "replace advice from your physio.",
                style = MaterialTheme.typography.bodySmall, color = Brand.Stone, modifier = Modifier.padding(top = 10.dp),
            )
            Text("Version 0.1.0", style = MaterialTheme.typography.labelSmall, color = Brand.Stone, modifier = Modifier.padding(top = 8.dp))
        }
        Spacer(Modifier.height(8.dp))
    }
}

@Composable
private fun PodCard(pod: PodState, thighRecording: Boolean, technical: Boolean, onConnect: () -> Unit) {
    val words = podWords(pod, thighRecording)
    val st = pod.status
    ByCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                Modifier.size(48.dp).clip(RoundedCornerShape(16.dp))
                    .background(if (pod.role == Role.THIGH) Brand.Mint else Brand.Sky),
                contentAlignment = Alignment.Center,
            ) { Text(podLetter(pod.role), style = MaterialTheme.typography.titleLarge, color = Brand.ForestDeep) }
            Spacer(Modifier.size(14.dp))
            Column(Modifier.weight(1f)) {
                Text(podName(pod.role), style = MaterialTheme.typography.titleMedium, color = Brand.Ink)
                Text(
                    listOfNotNull(
                        if (pod.role == Role.THIGH) "Above the knee" else "Below the knee",
                        st?.let { batteryWords(it.batteryMv) },
                    ).joinToString(" · "),
                    style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
                )
            }
        }
        Row(Modifier.padding(top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            StatusChip(words.text, words.tone, busy = words.busy)
            Spacer(Modifier.weight(1f))
            if (pod.link == GattConnection.State.DISCONNECTED && pod.address != null && !(pod.role == Role.SHANK && thighRecording)) {
                TextButton(onClick = onConnect) { Text("Connect", color = Brand.Forest, style = MaterialTheme.typography.labelLarge) }
            }
        }
        if (technical) {
            Spacer(Modifier.height(8.dp))
            DetailRow("Name", pod.name ?: "-")
            DetailRow("Address", pod.address ?: "-")
            pod.rssi?.let { DetailRow("Signal", "$it dBm") }
            DetailRow("Link", pod.link.name.lowercase())
            st?.let {
                DetailRow("State", it.stateLabel)
                DetailRow("Battery", if (it.batteryMv > 0) "%.2f V".format(it.batteryMv / 1000.0) else "no sensor")
                DetailRow("Firmware", it.firmware)
                DetailRow("IMU / set up", "${if (it.imuOk) "ok" else "ERROR"} / ${if (it.configOk) "yes" else "no"}")
                DetailRow("Session", it.sessionCounter.toString())
                DetailRow("Unsaved recordings", it.unsyncedSegments.toString())
                DetailRow("Log used / free", "${formatBytes(it.storedBytes)} / ${formatBytes(it.freeBytes)}")
            }
            pod.error?.let { DetailRow("Last error", it) }
        }
    }
}

@Composable
private fun SwitchRow(title: String, subtitle: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 10.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge, color = Brand.Ink)
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
        }
        Switch(
            checked = checked, onCheckedChange = onChange,
            colors = SwitchDefaults.colors(checkedTrackColor = Brand.Forest, checkedThumbColor = Brand.Cream,
                uncheckedTrackColor = Brand.Sand, uncheckedBorderColor = Brand.Line, uncheckedThumbColor = Brand.Stone),
        )
    }
}

@Composable
private fun LinkRow(title: String, onClick: () -> Unit) {
    TextButton(onClick = onClick, modifier = Modifier.fillMaxWidth()) {
        Text(title, Modifier.weight(1f), style = MaterialTheme.typography.bodyLarge, color = Brand.Ink)
        Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, contentDescription = null, tint = Brand.Stone)
    }
}
