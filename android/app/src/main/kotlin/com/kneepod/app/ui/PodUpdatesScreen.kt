package com.kneepod.app.ui

import android.provider.OpenableColumns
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
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.GattConnection
import com.kneepod.app.ble.PodClient
import com.kneepod.app.ble.PodState
import com.kneepod.app.sync.SyncProgress
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.SecondaryButton
import com.kneepod.app.ui.components.StatusChip
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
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
import kotlinx.coroutines.withTimeoutOrNull

/**
 * Me -> "Pods & updates": everything a patient needs to look after the pods without the
 * technical pages. Refresh (reconnect and re-read both pods), sync and clean up (the logs are
 * deleted from a pod only after the phone has saved and verified them), and firmware updates.
 */
class PodUpdatesViewModel(private val c: AppContainer) : ViewModel() {
    data class Ui(
        val busy: Boolean = false,
        val doing: String? = null,
        val message: String? = null,
        val error: String? = null,
        val progress: SyncProgress? = null,
        val fwName: String? = null,
        val fwSize: Long = 0,
        val fwWritten: Long = 0,
        val fwRole: Role? = null,
        val fwStartMs: Long = 0,
        val log: List<String> = emptyList(),
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var image: ByteArray? = null
    private var job: Job? = null
    private var otaClient: PodClient? = null

    private fun log(s: String) = _ui.update { it.copy(log = (it.log + s).takeLast(100)) }

    private fun run(doing: String, block: suspend () -> String) {
        if (_ui.value.busy) return
        _ui.update { it.copy(busy = true, doing = doing, error = null, message = null) }
        job = viewModelScope.launch {
            try {
                val msg = block()
                _ui.update { it.copy(message = msg) }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                _ui.update { it.copy(error = e.userMessage()) }
                log("Stopped: ${e.userMessage()}")
            } finally {
                otaClient = null
                _ui.update { it.copy(busy = false, doing = null, progress = null, fwRole = null) }
            }
        }
    }

    /** Reconnects whatever can be reached and re-reads its status. */
    fun refresh() = run("Checking your pods…") {
        val thigh = withTimeoutOrNull(25_000) { runCatching { c.pods.connect(Role.THIGH).refreshStatus() }.getOrNull() }
        val recording = thigh?.recording == true
        val shank = if (recording) null else withTimeoutOrNull(25_000) {
            runCatching { c.pods.connect(Role.SHANK).refreshStatus() }.getOrNull()
        }
        when {
            thigh == null && shank == null -> "Couldn't reach either pod. Are they switched on and nearby?"
            thigh == null -> "Shin pod OK. The thigh pod didn't answer; is it on?"
            recording -> "Thigh pod OK and recording. The shin pod keeps Bluetooth off while it records, that's normal."
            shank == null -> "Thigh pod OK. The shin pod didn't answer; is it on?"
            else -> "Both pods are connected and up to date on this screen."
        }
    }

    /** Download, verify and save every new log, then delete it from the pods. */
    fun syncAndClean() = run("Syncing and cleaning up…") {
        val t = c.sync.syncThigh(::log) { p -> _ui.update { it.copy(progress = p) } }
        val s = c.sync.syncShank(::log) { p -> _ui.update { it.copy(progress = p) } }
        "Saved ${t + s} new recording${if (t + s == 1) "" else "s"} on this phone and cleared them from the pods."
    }

    /** One tap: stop recording, download everything from both pods, verify, save, clear the pods. */
    fun stopAndFetchAll() = run("Stopping and fetching everything…") {
        val thigh = c.pods.connect(Role.THIGH)
        if (thigh.refreshStatus().recording) {
            log("Thigh: STOP")
            thigh.stop() // seals the open recording so it can be fetched; the shin pod stops with it
        }
        val t = c.sync.syncThigh(::log) { p -> _ui.update { it.copy(progress = p) } }
        val s = c.sync.syncShank(::log) { p -> _ui.update { it.copy(progress = p) } }
        runCatching { c.pods.connect(Role.THIGH).refreshStatus() }
        "Recording stopped. Fetched ${t + s} recording${if (t + s == 1) "" else "s"} and cleared both pods."
    }

    /** Deletes everything on both pods, synced or not. The UI asks first. */
    fun eraseAll() = run("Erasing the pods…") {
        val t = runCatching { c.sync.eraseThigh(::log) }
        val s = runCatching { c.sync.eraseShank(::log) }
        runCatching { c.pods.connect(Role.THIGH).refreshStatus() }
        val gone = (t.getOrNull() ?: 0) + (s.getOrNull() ?: 0)
        when {
            t.isFailure && s.isFailure -> throw t.exceptionOrNull()!!
            t.isFailure -> "Shin pod erased ($gone recordings). Couldn't reach the thigh pod: ${t.exceptionOrNull()!!.userMessage()}"
            s.isFailure -> "Thigh pod erased ($gone recordings). Couldn't reach the shin pod: ${s.exceptionOrNull()!!.userMessage()}"
            else -> "Both pods are empty ($gone recordings removed)."
        }
    }

    fun setImage(name: String, bytes: ByteArray) {
        image = bytes
        _ui.update { it.copy(fwName = name, fwSize = bytes.size.toLong(), fwWritten = 0, message = null, error = null) }
    }

    fun update(role: Role) {
        val img = image ?: return
        run("Updating the ${podLabel(role)}…") {
            _ui.update { it.copy(fwRole = role, fwWritten = 0, fwStartMs = System.currentTimeMillis()) }
            val send: suspend (PodClient) -> Unit = { client ->
                otaClient = client
                client.otaUpdate(img) { w, _ -> _ui.update { it.copy(fwWritten = w) } }
            }
            if (role == Role.SHANK) {
                c.ops.withShank(::log, send) // stops the thigh's recording for the shin pod's window
            } else {
                val thigh = c.pods.connect(Role.THIGH)
                // A pod refuses an update while it records: stop first (the recording so far is kept).
                if (thigh.refreshStatus().recording) { log("Thigh: STOP before the update"); thigh.stop() }
                send(thigh)
            }
            val s = (System.currentTimeMillis() - _ui.value.fwStartMs) / 1000.0
            log("OTA ${role.name}: ${img.size} B in %.1f s (%.1f KB/s)".format(s, img.size / 1024.0 / s.coerceAtLeast(0.1)))
            "Sent in ${s.toInt()} s and checked. The ${podLabel(role)} is restarting with the new version; tap Refresh in a moment."
        }
    }

    fun cancel() {
        job?.cancel()
        val client = otaClient
        viewModelScope.launch { client?.otaAbortQuietly() }
    }
}

private fun podLabel(role: Role) = if (role == Role.THIGH) "thigh pod" else "shin pod"

@Composable
fun PodUpdatesScreen(container: AppContainer, onBack: () -> Unit) {
    val vm: PodUpdatesViewModel = viewModel { PodUpdatesViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val pods by container.pods.pods.collectAsStateWithLifecycle()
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
                context.contentResolver.openInputStream(uri)?.use { it.readBytes() }?.let { name to it }
            }
            picked?.let { vm.setImage(it.first, it.second) }
        }
    }
    LaunchedEffect(Unit) { container.pods.connectInBackground(Role.THIGH) }
    var confirmErase by remember { mutableStateOf(false) }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = onBack, enabled = !ui.busy || ui.fwRole == null) {
                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back", tint = Brand.Ink)
            }
            Text("Pods & updates", style = MaterialTheme.typography.titleLarge, color = Brand.Ink)
        }

        for (role in Role.entries) PodHealth(pods.getValue(role))

        if (ui.busy && ui.fwRole == null) {
            FriendlyBanner(ui.doing ?: "Working…", Tone.INFO)
        }
        PrimaryButton("Stop & fetch everything", onClick = vm::stopAndFetchAll, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
        SecondaryButton("Refresh pods", onClick = vm::refresh, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
        SecondaryButton("Sync & clean up pods", onClick = vm::syncAndClean, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
        Text(
            "Sync copies new recordings to this phone, checks every byte, and only then deletes them from the pods, " +
                "so the pods always have room. Syncing the shin pod pauses recording for a moment.",
            style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
        )
        ui.progress?.let { p ->
            ByCard {
                Text("${podLabel(p.role).replaceFirstChar { it.uppercase() }}: recording ${p.index} of ${p.total}",
                    style = MaterialTheme.typography.bodyMedium, color = Brand.Ink)
                LinearProgressIndicator(
                    progress = { if (p.size > 0) (p.bytes.toFloat() / p.size).coerceIn(0f, 1f) else 0f },
                    modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
                )
            }
        }

        Eyebrow("Software update")
        ByCard {
            Text(
                "Pick an update file you were sent (.bin) and choose a pod. It's sent in one go and checked with a " +
                    "checksum before the pod switches; if anything is wrong the pod keeps its current version.",
                style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
            )
            Text(
                ui.fwName?.let { "File: $it (${formatBytes(ui.fwSize)})" } ?: "No file picked yet.",
                style = MaterialTheme.typography.bodyMedium, color = Brand.Ink, modifier = Modifier.padding(top = 8.dp),
            )
            SecondaryButton("Pick update file", onClick = { picker.launch(arrayOf("*/*")) }, enabled = !ui.busy,
                modifier = Modifier.fillMaxWidth().padding(top = 8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 8.dp)) {
                PrimaryButton("Update thigh", onClick = { vm.update(Role.THIGH) }, enabled = !ui.busy && ui.fwName != null,
                    modifier = Modifier.weight(1f))
                PrimaryButton("Update shin", onClick = { vm.update(Role.SHANK) }, enabled = !ui.busy && ui.fwName != null,
                    modifier = Modifier.weight(1f))
            }
            ui.fwRole?.let { role ->
                val frac = (ui.fwWritten.toFloat() / ui.fwSize.coerceAtLeast(1)).coerceIn(0f, 1f)
                val secs = (System.currentTimeMillis() - ui.fwStartMs) / 1000.0
                val rate = if (secs > 1) ui.fwWritten / 1024.0 / secs else 0.0
                LinearProgressIndicator(progress = { frac }, modifier = Modifier.fillMaxWidth().padding(top = 12.dp))
                Text(
                    "${podLabel(role).replaceFirstChar { it.uppercase() }}: ${(frac * 100).toInt()}%  ·  " +
                        "${formatBytes(ui.fwWritten)} of ${formatBytes(ui.fwSize)}" + if (rate > 0) "  ·  %.1f KB/s".format(rate) else "",
                    style = MaterialTheme.typography.bodySmall, color = Brand.Stone, modifier = Modifier.padding(top = 4.dp),
                )
                TextButton(onClick = vm::cancel) { Text("Cancel update") }
            }
        }

        Eyebrow("Storage")
        ByCard {
            Text(
                "Erase removes every recording from both pods, including ones not yet on this phone. " +
                    "Use it to start fresh. Recordings already on this phone are kept.",
                style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
            )
            TextButton(onClick = { confirmErase = true }, enabled = !ui.busy, modifier = Modifier.fillMaxWidth().padding(top = 4.dp)) {
                Text("Erase all data on the pods", color = Brand.Rust)
            }
        }
        if (confirmErase) {
            val waiting = pods.values.sumOf { it.status?.unsyncedSegments ?: 0 }
            AlertDialog(
                onDismissRequest = { confirmErase = false },
                title = { Text("Erase both pods?") },
                text = {
                    Text(
                        if (waiting > 0) "$waiting recording${if (waiting == 1) " is" else "s are"} not on this phone yet and will be lost. " +
                            "Recording stops. This can't be undone."
                        else "Everything on the pods is removed and recording stops. Recordings already on this phone are kept.",
                    )
                },
                confirmButton = { TextButton(onClick = { confirmErase = false; vm.eraseAll() }) { Text("Erase", color = Brand.Rust) } },
                dismissButton = { TextButton(onClick = { confirmErase = false }) { Text("Cancel") } },
            )
        }

        ui.message?.let { FriendlyBanner(it, Tone.GOOD) }
        ui.error?.let { FriendlyBanner(it, Tone.WARM) }
        if (container.prefs.technicalDetails && ui.log.isNotEmpty()) {
            ByCard(color = Brand.Sand, border = null) {
                Eyebrow("Technical log")
                ui.log.takeLast(12).forEach { Text(it, style = MaterialTheme.typography.bodySmall, color = Brand.Stone) }
            }
        }
    }
}

@Composable
private fun PodHealth(p: PodState) {
    val st = p.status
    val ready = p.link == GattConnection.State.READY
    ByCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(podLabel(p.role).replaceFirstChar { it.uppercase() }, style = MaterialTheme.typography.titleMedium,
                color = Brand.Ink, modifier = Modifier.weight(1f))
            StatusChip(
                when {
                    ready && st?.recording == true -> "Recording"
                    ready -> "Connected"
                    p.link == GattConnection.State.DISCONNECTED -> "Not connected"
                    else -> "Connecting"
                },
                when {
                    ready -> Tone.GOOD
                    p.link == GattConnection.State.DISCONNECTED -> Tone.NEUTRAL
                    else -> Tone.INFO
                },
                busy = !ready && p.link != GattConnection.State.DISCONNECTED,
            )
        }
        if (st != null) {
            DetailRow("Version", "${st.fwMajor}.${st.fwMinor}")
            DetailRow("Battery", if (st.batteryMv > 0) "%.2f V".format(st.batteryMv / 1000.0) else "not measured")
            DetailRow("Recordings waiting to sync", "${st.unsyncedSegments}")
            DetailRow("Storage free", formatBytes(st.freeBytes))
        } else {
            Text("Tap Refresh to read this pod.", style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
                modifier = Modifier.padding(top = 6.dp))
        }
    }
}
