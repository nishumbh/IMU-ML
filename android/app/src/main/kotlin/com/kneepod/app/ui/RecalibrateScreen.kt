package com.kneepod.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.PodClient
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.ChoiceCard
import com.kneepod.app.ui.components.CountdownRing
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.Calibration
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.Role
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/**
 * Recalibrate already set-up pods: the still check (CAL_STILL: gyro bias + accel offset) again,
 * for one pod or both, without pairing again. Use it after a drop, a big temperature change,
 * reflashing, or when a still pod shows a drifting angle.
 *
 * Reaching the shin pod: it has BLE on only while it is not logging. If it is already connected
 * (thigh off: it waits in shank-sync) or advertising, it is used directly; otherwise the thigh is
 * asked to stop and send SHANK_SYNC (PodOps.withShank), and resumes recording afterwards.
 */
class RecalibrateViewModel(private val c: AppContainer) : ViewModel() {
    enum class Step { CHOOSE, POD, DONE }

    data class Result(val role: Role, val cal: PodRecord.Cal)

    data class Ui(
        val step: Step = Step.CHOOSE,
        val queue: List<Role> = emptyList(),
        val busy: Boolean = false,
        val status: String? = null,
        val last: PodRecord.Cal? = null,
        val done: List<Result> = emptyList(),
        val error: String? = null,
        val log: List<String> = emptyList(),
    ) {
        val current: Role? get() = queue.firstOrNull()
    }

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    private fun log(s: String) = _ui.update { it.copy(log = it.log + s) }

    fun storedVersion(role: Role) = c.prefs.calibration(role).version

    fun choose(roles: List<Role>) = _ui.update { Ui(step = Step.POD, queue = roles) }

    fun back() = _ui.update { Ui() }

    fun skipCurrent() = advance()

    private fun advance() = _ui.update {
        val rest = it.queue.drop(1)
        it.copy(queue = rest, step = if (rest.isEmpty()) Step.DONE else Step.POD, last = null, status = null, error = null)
    }

    fun next() = advance()

    fun calibrate(seconds: Int = 5) {
        val role = _ui.value.current ?: return
        if (_ui.value.busy) return
        _ui.update { it.copy(busy = true, error = null, last = null, status = "Reaching the ${podName(role)}…") }
        viewModelScope.launch {
            try {
                val measure: suspend (PodClient) -> PodRecord.Cal = { client ->
                    _ui.update { it.copy(status = "Measuring… keep it still") }
                    log("${role.name.lowercase()}: CAL_STILL $seconds s")
                    c.ops.calibrate(client, seconds, ::log)
                }
                val cal = if (role == Role.THIGH) measure(c.pods.connect(Role.THIGH)) else withShank(measure)
                if (cal.ok) {
                    c.prefs.updateCalibration(role, Calibration.fromCal(cal))
                    log("${role.name.lowercase()}: calibration v${cal.calibVersion} stored")
                    _ui.update { it.copy(last = cal, done = it.done + Result(role, cal)) }
                } else {
                    log("${role.name.lowercase()}: rejected (${cal.statusLabel})")
                    _ui.update { it.copy(last = cal) }
                }
            } catch (e: Exception) {
                _ui.update { it.copy(error = friendlyError(e.message)) }
                log("error: ${e.userMessage()}")
            } finally {
                _ui.update { it.copy(busy = false, status = null) }
            }
        }
    }

    private suspend fun <T> withShank(block: suspend (PodClient) -> T): T {
        // 1. Already connected (the thigh is off, so the shin pod keeps BLE open).
        c.pods.client(Role.SHANK)?.let { return block(it) }
        // 2. Advertising on its own: connect directly, leave the thigh alone.
        if (c.pods.client(Role.THIGH) == null && c.pods.scanFor(Role.SHANK, 6_000)) {
            val shank = c.pods.connect(Role.SHANK)
            try {
                return block(shank)
            } finally {
                delay(200)
                c.pods.disconnect(Role.SHANK)
            }
        }
        // 3. The thigh is on and the shin pod is logging: ask the thigh to open its BLE.
        return c.ops.withShank(::log, block)
    }

    companion object {
        fun podName(role: Role) = if (role == Role.THIGH) "thigh pod (T)" else "shin pod (S)"
    }
}

@Composable
fun RecalibrateScreen(container: AppContainer, onBack: () -> Unit) {
    val vm: RecalibrateViewModel = viewModel { RecalibrateViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = { if (ui.step == RecalibrateViewModel.Step.CHOOSE || ui.step == RecalibrateViewModel.Step.DONE) onBack() else vm.back() },
                enabled = !ui.busy) {
                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back", tint = Brand.Ink)
            }
            Text("Recalibrate pods", style = MaterialTheme.typography.titleLarge, color = Brand.Ink)
        }
        when (ui.step) {
            RecalibrateViewModel.Step.CHOOSE -> Choose(vm)
            RecalibrateViewModel.Step.POD -> Pod(ui, vm)
            RecalibrateViewModel.Step.DONE -> Done(ui, onBack, vm::back)
        }
        if (container.prefs.technicalDetails && ui.log.isNotEmpty()) {
            ByCard(color = Brand.Sand, border = null) {
                Eyebrow("Technical log")
                ui.log.takeLast(12).forEach { Text(it, style = MaterialTheme.typography.bodySmall, color = Brand.Stone) }
            }
        }
    }
}

@Composable
private fun Choose(vm: RecalibrateViewModel) {
    Text(
        "Your pods stay paired; this only redoes the 5-second still check that removes each sensor's offset. " +
            "Do it after a drop, a big temperature change, a firmware update, or if the angle drifts while you stand still.",
        style = MaterialTheme.typography.bodyLarge, color = Brand.Ink,
    )
    FriendlyBanner("Take the pods off your leg first. You'll lay each one flat on a table.", Tone.INFO)
    ChoiceCard("Both pods", "Thigh first, then shin. About a minute.", Brand.Mint.copy(alpha = 0.7f),
        art = { Badge("T+S", Brand.White) }, onClick = { vm.choose(listOf(Role.THIGH, Role.SHANK)) })
    ChoiceCard("Thigh pod only", "Current: " + versionText(vm.storedVersion(Role.THIGH)), Brand.Sky.copy(alpha = 0.6f),
        art = { Badge("T", Brand.White) }, onClick = { vm.choose(listOf(Role.THIGH)) })
    ChoiceCard("Shin pod only", "Current: " + versionText(vm.storedVersion(Role.SHANK)), Brand.Peach.copy(alpha = 0.6f),
        art = { Badge("S", Brand.White) }, onClick = { vm.choose(listOf(Role.SHANK)) })
    Text(
        "To reset the knee's 0° (straight leg) instead, use Set zero on the live data page; it does not need this.",
        style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
    )
}

private fun versionText(v: Int) = if (v == 0) "not calibrated" else "calibration v$v"

@Composable
private fun Pod(ui: RecalibrateViewModel.Ui, vm: RecalibrateViewModel) {
    val role = ui.current ?: return
    val name = RecalibrateViewModel.podName(role)
    Box(
        Modifier.fillMaxWidth().height(170.dp).clip(MaterialTheme.shapes.extraLarge)
            .background((if (role == Role.THIGH) Brand.Mint else Brand.Sky).copy(alpha = 0.7f)),
        contentAlignment = Alignment.Center,
    ) {
        when {
            ui.busy -> CountdownRing(0.5f, "Still…", size = 120.dp)
            ui.last?.ok == true -> Text("✓", style = MaterialTheme.typography.displayMedium, color = Brand.Forest)
            else -> Badge(if (role == Role.THIGH) "T" else "S", Brand.White)
        }
    }
    Text("Lay the $name flat on a table, lid up, and don't touch the table for 5 seconds.",
        style = MaterialTheme.typography.bodyLarge, color = Brand.Ink)
    if (role == Role.SHANK) Text(
        "If the thigh pod is on, it pauses recording for a moment so the phone can reach the shin pod.",
        style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
    )
    ui.status?.let { FriendlyBanner(it, Tone.INFO) }
    ui.error?.let { FriendlyBanner(it, Tone.WARM) }
    val cal = ui.last
    if (cal != null) {
        if (cal.ok) {
            FriendlyBanner("Done: calibration v${cal.calibVersion} saved on the pod and the phone.", Tone.GOOD)
            ByCard {
                Eyebrow("New values (sensor counts)")
                DetailRow("Gyro bias x y z", cal.gyroBias.joinToString(" "))
                DetailRow("Accel offset x y z", cal.accelOffset.joinToString(" "))
                DetailRow("Gravity measured", "%.3f g".format(cal.accelNorm))
            }
        } else {
            FriendlyBanner(
                when (cal.status) {
                    com.kneepod.protocol.CalStatus.GRAVITY -> "The sensor reads an unusual gravity value. Lay it flat and retry; if it repeats, the sensor may be faulty."
                    com.kneepod.protocol.CalStatus.FEW_SAMPLES -> "Too few samples arrived. Try again."
                    else -> "It moved a little. Lay it flat, don't touch the table, and try again."
                },
                Tone.NOTICE,
            )
        }
    }
    if (cal?.ok == true) {
        PrimaryButton(if (ui.queue.size > 1) "Next: shin pod" else "Finish", onClick = vm::next, modifier = Modifier.fillMaxWidth())
    } else {
        PrimaryButton(if (cal == null && ui.error == null) "Start the still check" else "Try again", onClick = { vm.calibrate() },
            enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
        TextButton(onClick = vm::skipCurrent, enabled = !ui.busy) {
            Text("Skip this pod", color = Brand.Stone, style = MaterialTheme.typography.labelLarge)
        }
    }
}

@Composable
private fun Done(ui: RecalibrateViewModel.Ui, onBack: () -> Unit, onAgain: () -> Unit) {
    if (ui.done.isEmpty()) {
        FriendlyBanner("Nothing was changed.", Tone.NEUTRAL)
    } else {
        FriendlyBanner("All set. Clip the pods back on: T above the knee, S below.", Tone.GOOD)
        ByCard {
            for (r in ui.done) DetailRow(if (r.role == Role.THIGH) "Thigh pod" else "Shin pod", "calibration v${r.cal.calibVersion}")
        }
        Text("Set the straight-leg zero again before your next exercise (it happens in Get ready, or Set zero on live data).",
            style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
    }
    PrimaryButton("Done", onClick = onBack, modifier = Modifier.fillMaxWidth())
    TextButton(onClick = onAgain) { Text("Recalibrate another pod", color = Brand.Forest, style = MaterialTheme.typography.labelLarge) }
}

@Composable
private fun Badge(text: String, color: Color) {
    Box(Modifier.size(64.dp).clip(RoundedCornerShape(20.dp)).background(color), contentAlignment = Alignment.Center) {
        Text(text, style = MaterialTheme.typography.titleLarge, color = Brand.ForestDeep)
    }
}
