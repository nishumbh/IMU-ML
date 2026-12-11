package com.kneepod.app.ui

import android.content.Intent
import android.provider.Settings
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.BlePermissions
import com.kneepod.app.ble.GattConnection
import com.kneepod.app.ble.PodState
import com.kneepod.protocol.Exercise
import com.kneepod.protocol.Role

/** Scan, show both pods with their link and status, connect / disconnect, start setup. */
@Composable
fun PodsScreen(container: AppContainer, onSetup: () -> Unit) {
    val repo = container.pods
    val pods by repo.pods.collectAsStateWithLifecycle()
    val scanning by repo.scanning.collectAsStateWithLifecycle()
    val context = LocalContext.current
    DisposableEffect(Unit) { onDispose { repo.stopScan() } }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("Pods", style = MaterialTheme.typography.headlineSmall)
        if (!repo.bluetoothOn) ErrorText("Bluetooth is off. Turn it on to find the pods.")
        if (BlePermissions.locationServicesNeeded(context)) {
            ErrorText("Android 10-11 finds BLE devices only while Location is on.")
            TextButton(onClick = { context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS)) }) {
                Text("Open location settings")
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = { if (scanning) repo.stopScan() else repo.startScan() }) {
                Text(if (scanning) "Stop scan" else "Scan")
            }
            OutlinedButton(onClick = onSetup) {
                Text(if (container.prefs.setupDone) "Run setup again" else "First-time setup")
            }
        }
        Text(
            "Pairing: Android asks for a 6-digit passkey. It is printed on the pod's serial log " +
                "(USB: firmware/knee_pod_s3/tools/provision.py show-passkey). A logging shank does not " +
                "advertise; the Sync screen opens its Bluetooth through the thigh.",
            style = MaterialTheme.typography.bodySmall,
        )
        for (role in Role.entries) {
            PodCard(
                pods.getValue(role),
                savedPasskey = container.passkeys.load(role),
                onConnect = { repo.connectInBackground(role) },
                onDisconnect = { repo.disconnect(role) },
                onForget = { repo.forgetInBackground(role) },
            )
        }
    }
}

@Composable
private fun PodCard(pod: PodState, savedPasskey: String?, onConnect: () -> Unit, onDisconnect: () -> Unit, onForget: () -> Unit) {
    val title = if (pod.role == Role.THIGH) "Thigh pod" else "Shank pod"
    SectionCard(title) {
        KeyValue("Name", pod.name ?: "-")
        KeyValue("Address", pod.address ?: "not found yet")
        pod.rssi?.let { KeyValue("Signal", "$it dBm") }
        KeyValue("Link", when (pod.link) {
            GattConnection.State.DISCONNECTED -> "disconnected"
            GattConnection.State.CONNECTING -> "connecting..."
            GattConnection.State.BONDING -> "pairing: enter the passkey"
            GattConnection.State.DISCOVERING -> "setting up..."
            GattConnection.State.READY -> "connected"
        })
        pod.status?.let { st ->
            KeyValue("State", st.stateLabel)
            st.exercise?.let { KeyValue("Exercise", Exercise.label(it)) }
            KeyValue("Battery", "%.2f V".format(st.batteryMv / 1000.0))
            KeyValue("Firmware", st.firmware)
            KeyValue("IMU / provisioned", "${if (st.imuOk) "ok" else "ERROR"} / ${if (st.configOk) "yes" else "no"}")
            KeyValue("Session", st.sessionCounter.toString())
            KeyValue("Unsynced segments", st.unsyncedSegments.toString())
            KeyValue("Log used / free", "${formatBytes(st.storedBytes)} / ${formatBytes(st.freeBytes)}")
            if (st.overwrittenUnsynced > 0) ErrorText("${st.overwrittenUnsynced} segments were overwritten before sync")
        }
        if (savedPasskey != null) {
            var show by remember(pod.role) { mutableStateOf(false) }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 4.dp)) {
                Text("Saved passkey", Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
                Text(if (show) savedPasskey else "••••••", style = MaterialTheme.typography.bodyMedium)
                TextButton(onClick = { show = !show }) { Text(if (show) "Hide" else "Show") }
            }
            Text("Type this into the Android pairing dialog if it asks for a passkey.",
                style = MaterialTheme.typography.bodySmall)
        }
        ErrorText(pod.error)
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 8.dp)) {
            if (pod.link == GattConnection.State.DISCONNECTED) {
                Button(onClick = onConnect, enabled = pod.address != null) { Text("Connect") }
            } else {
                OutlinedButton(onClick = onDisconnect) { Text("Disconnect") }
            }
            TextButton(onClick = onForget, enabled = pod.address != null) { Text("Forget paired phone (remove Android bond)") }
        }
    }
}
