package com.kneepod.app.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.PodClient
import com.kneepod.app.sync.SyncProgress
import com.kneepod.protocol.Role
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import android.provider.OpenableColumns

class SyncViewModel(private val c: AppContainer) : ViewModel() {
    data class Ui(
        val busy: Boolean = false,
        val progress: SyncProgress? = null,
        val log: List<String> = emptyList(),
        val error: String? = null,
        val wifiSsid: String? = null,
        val otaName: String? = null,
        val otaSize: Long = 0,
        val otaWritten: Long = 0,
        val otaResult: String? = null,
    )

    private val _ui = MutableStateFlow(Ui(wifiSsid = c.wifiSync.configuredSsid()))
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    private fun log(s: String) = _ui.update { it.copy(log = (it.log + s).takeLast(200)) }
    private fun progress(p: SyncProgress?) = _ui.update { it.copy(progress = p) }

    fun sync(thigh: Boolean, shank: Boolean) = run("sync again to resume") {
        if (thigh) log("Thigh: ${c.sync.syncThigh(::log, ::progress)} segments synced")
        if (shank) log("Shank: ${c.sync.syncShank(::log, ::progress)} segments synced")
    }

    /** Never logs the password; the String itself cannot be wiped (Compose text state). */
    fun saveWifi(ssid: String, password: String) = run("nothing was stored") {
        c.wifiSync.sendCredentials(ssid.trim(), password, ::log)
        _ui.update { it.copy(wifiSsid = c.wifiSync.configuredSsid()) }
    }

    fun clearWifi() = run("try again") {
        c.wifiSync.clearCredentials(::log)
        _ui.update { it.copy(wifiSsid = c.wifiSync.configuredSsid()) }
    }

    fun syncWifi() = run("sync again to resume") {
        log("Thigh: ${c.wifiSync.sync(::log, ::progress)} segments synced over Wi-Fi")
    }

    // ---- firmware OTA over BLE ----

    private var otaImage: ByteArray? = null
    private var otaJob: Job? = null
    private var otaClient: PodClient? = null

    fun setOtaImage(name: String, bytes: ByteArray) {
        otaImage = bytes
        _ui.update { it.copy(otaName = name, otaSize = bytes.size.toLong(), otaWritten = 0, otaResult = null) }
        log("OTA image: $name (${formatBytes(bytes.size.toLong())})")
    }

    fun otaStart(shank: Boolean) {
        val image = otaImage ?: return
        if (_ui.value.busy) return
        _ui.update { it.copy(busy = true, error = null, otaWritten = 0, otaResult = null) }
        otaJob = viewModelScope.launch {
            try {
                val update: suspend (PodClient) -> Unit = { client ->
                    otaClient = client
                    client.otaUpdate(image) { written, _ -> _ui.update { it.copy(otaWritten = written) } }
                }
                if (shank) c.ops.withShank(::log, update) else update(c.pods.connect(Role.THIGH))
                val msg = "Update sent to the ${if (shank) "shank" else "thigh"} pod; it is rebooting into the new " +
                    "firmware. Reconnect and check the firmware version on the Pods screen."
                _ui.update { it.copy(otaResult = msg) }
                log("OTA: $msg")
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                _ui.update { it.copy(error = e.userMessage()) }
                log("OTA stopped: ${e.userMessage()} (pick the file and start again)")
            } finally {
                otaClient = null
                _ui.update { it.copy(busy = false) }
            }
        }
    }

    fun otaCancel() {
        otaJob?.cancel()
        val client = otaClient
        viewModelScope.launch { client?.otaAbortQuietly() }
    }

    private fun run(hint: String, block: suspend () -> Unit) {
        if (_ui.value.busy) return
        _ui.update { it.copy(busy = true, error = null) }
        viewModelScope.launch {
            try {
                block()
            } catch (e: Exception) {
                _ui.update { it.copy(error = e.userMessage()) }
                log("Stopped: ${e.userMessage()} ($hint)")
            } finally {
                _ui.update { it.copy(busy = false, progress = null) }
            }
        }
    }
}

@Composable
fun SyncScreen(container: AppContainer) {
    val vm: SyncViewModel = viewModel { SyncViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val picked = withContext(Dispatchers.IO) {
                val name = context.contentResolver.query(uri, null, null, null, null)?.use { cur ->
                    val i = cur.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (i >= 0 && cur.moveToFirst()) cur.getString(i) else null
                } ?: "firmware.bin"
                val bytes = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
                if (bytes == null) null else name to bytes
            }
            if (picked != null) vm.setOtaImage(picked.first, picked.second)
        }
    }
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("Sync", style = MaterialTheme.typography.headlineSmall)
        Text(
            "Downloads the pods' flash logs over Bluetooth, checks every CRC, saves them on this phone and " +
                "then marks them synced on the pod. Syncing the shank briefly stops the thigh's recording " +
                "(the shank opens Bluetooth only while the thigh is stopped).",
            style = MaterialTheme.typography.bodySmall,
        )
        Button(onClick = { vm.sync(thigh = true, shank = true) }, enabled = !ui.busy, modifier = Modifier.fillMaxWidth()) {
            Text("Sync both pods")
        }
        OutlinedButton(onClick = { vm.sync(thigh = true, shank = false) }, enabled = !ui.busy, modifier = Modifier.fillMaxWidth()) {
            Text("Sync thigh only")
        }
        OutlinedButton(onClick = { vm.sync(thigh = false, shank = true) }, enabled = !ui.busy, modifier = Modifier.fillMaxWidth()) {
            Text("Sync shank only")
        }
        WifiCard(ui, container.wifiSync.available, vm)
        OtaCard(ui, vm) { picker.launch(arrayOf("*/*")) }
        ErrorText(ui.error)
        ui.progress?.let { p ->
            SectionCard("${p.role.name.lowercase()} ${p.segment} (${p.index}/${p.total})") {
                LinearProgressIndicator(
                    progress = { if (p.size > 0) (p.bytes.toFloat() / p.size).coerceIn(0f, 1f) else 0f },
                    modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp),
                )
                Text("${formatBytes(p.bytes)} of ${formatBytes(p.size)}")
            }
        }
        if (ui.busy && ui.progress == null) LinearProgressIndicator(Modifier.fillMaxWidth())
        SectionCard("Log") { ui.log.takeLast(40).forEach { Text(it, style = MaterialTheme.typography.bodySmall) } }
    }
}

/**
 * Firmware OTA over BLE: pick a .bin, send it to the thigh (direct) or the shank (through its
 * Bluetooth window). The pod verifies the SHA-256 and rolls back by itself if the new image fails.
 */
@Composable
private fun OtaCard(ui: SyncViewModel.Ui, vm: SyncViewModel, onPick: () -> Unit) {
    SectionCard("Firmware update (BLE)") {
        Text(
            "Send a firmware .bin to a pod over Bluetooth. The pod checks the SHA-256, switches to the new " +
                "slot and reboots; if the new firmware fails to boot, the old one comes back. The thigh must " +
                "not be recording. This takes a few minutes over Bluetooth.",
            style = MaterialTheme.typography.bodySmall,
        )
        Text(
            if (ui.otaName != null) "Image: ${ui.otaName} (${formatBytes(ui.otaSize)})" else "No image picked yet.",
            style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 8.dp),
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 8.dp)) {
            OutlinedButton(onClick = onPick, enabled = !ui.busy) { Text("Pick .bin file") }
            Button(onClick = { vm.otaStart(shank = false) }, enabled = !ui.busy && ui.otaName != null) { Text("Update thigh") }
            OutlinedButton(onClick = { vm.otaStart(shank = true) }, enabled = !ui.busy && ui.otaName != null) { Text("Update shank") }
        }
        if (ui.busy && ui.otaName != null && ui.otaResult == null && ui.progress == null) {
            LinearProgressIndicator(
                progress = { (ui.otaWritten.toFloat() / ui.otaSize.coerceAtLeast(1)).coerceIn(0f, 1f) },
                modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
            )
            Text("${formatBytes(ui.otaWritten)} of ${formatBytes(ui.otaSize)}")
            TextButton(onClick = vm::otaCancel) { Text("Cancel update") }
        }
        ui.otaResult?.let { Text(it, modifier = Modifier.padding(top = 8.dp)) }
    }
}

/**
 * Thigh Wi-Fi sync: store the home network on the thigh (WIFI_SET with a new sync key), then sync
 * over Wi-Fi. The phone must be on the same network. The shank still syncs over Bluetooth.
 */
@Composable
private fun WifiCard(ui: SyncViewModel.Ui, available: Boolean, vm: SyncViewModel) {
    var ssid by rememberSaveable { mutableStateOf(ui.wifiSsid ?: "") }
    var password by remember { mutableStateOf("") } // not saveable: never in the saved-state Bundle
    SectionCard("Wi-Fi sync (thigh)") {
        Text(
            if (ui.wifiSsid != null) "Thigh network: ${ui.wifiSsid}. Keep this phone on the same Wi-Fi (2.4 GHz)."
            else "Store your home Wi-Fi on the thigh once; the thigh then uploads its log over Wi-Fi " +
                "(encrypted), much faster than Bluetooth. Recording pauses during the sync.",
            style = MaterialTheme.typography.bodySmall,
        )
        Button(
            onClick = vm::syncWifi,
            enabled = available && !ui.busy && ui.wifiSsid != null,
            modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
        ) { Text("Sync thigh over Wi-Fi") }
        OutlinedTextField(
            value = ssid, onValueChange = { ssid = it }, label = { Text("Wi-Fi name (SSID)") },
            singleLine = true, modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
        )
        OutlinedTextField(
            value = password, onValueChange = { password = it }, label = { Text("Password (empty for an open network)") },
            singleLine = true, visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
            modifier = Modifier.fillMaxWidth(),
        )
        OutlinedButton(
            onClick = { vm.saveWifi(ssid, password); password = "" },
            enabled = available && !ui.busy && ssid.isNotBlank(),
            modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
        ) { Text(if (ui.wifiSsid == null) "Save Wi-Fi on the thigh" else "Replace Wi-Fi on the thigh (new key)") }
        if (ui.wifiSsid != null) {
            TextButton(onClick = vm::clearWifi, enabled = !ui.busy, modifier = Modifier.fillMaxWidth()) {
                Text("Erase Wi-Fi from the thigh")
            }
        }
    }
}
