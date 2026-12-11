package com.kneepod.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.Alignment
import androidx.compose.ui.draw.clip
import com.kneepod.app.ui.brand.BrandMark
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.CountdownRing
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.StepDots
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.PodClient
import com.kneepod.protocol.Calibration
import com.kneepod.protocol.Mac
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.Provisioning
import com.kneepod.protocol.Role
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/**
 * First-time setup, following firmware/README.md "First-connection flow" and ble_share cmd_provision:
 *  1 INFO       connect + pair both, GETINFO both (if the thigh is already provisioned: STOP +
 *               SHANK_SYNC first so a provisioned shank opens BLE), check roles.
 *  2 PROVISION  new PMK/LMK (SecureRandom), PROVISION the shank (no STOP), then STOP + PROVISION
 *               the thigh. Keys are kept Keystore-encrypted only until both said OK.
 *  3 POWER      power-cycle both pods (the pairing applies at boot).
 *  4 TIME       reconnect the thigh (it now auto-records), TIME.
 *  5 CAL_THIGH  thigh lying still: STOP, CAL_STILL, START.
 *  6 CAL_SHANK  shank lying still: thigh STOP + SHANK_SYNC, connect shank, CAL_STILL, thigh START.
 *  7 DONE       wear the pods; MARK standing zero from the Live screen.
 */
class SetupViewModel(private val c: AppContainer) : ViewModel() {
    enum class Step(val title: String) {
        INFO("Find and pair both pods"),
        PROVISION("Pair the pods with each other"),
        POWER("Power-cycle both pods"),
        TIME("Set the clock"),
        CAL_THIGH("Calibrate the thigh pod"),
        CAL_SHANK("Calibrate the shank pod"),
        DONE("Done"),
    }

    data class Ui(
        val step: Step = Step.INFO,
        val busy: Boolean = false,
        val log: List<String> = emptyList(),
        val error: String? = null,
        val thigh: PodRecord.Info? = null,
        val shank: PodRecord.Info? = null,
        val cal: PodRecord.Cal? = null,
        val storedCal: PodRecord.Cal? = null,
    )

    private val _ui = MutableStateFlow(Ui(step = if (c.secrets.hasKeys()) Step.PROVISION else Step.INFO))
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    private fun log(s: String) = _ui.update { it.copy(log = it.log + s) }

    private fun run(block: suspend () -> Unit) {
        if (_ui.value.busy) return
        _ui.update { it.copy(busy = true, error = null) }
        viewModelScope.launch {
            try {
                block()
            } catch (e: Exception) {
                _ui.update { it.copy(error = e.userMessage()) }
            } finally {
                _ui.update { it.copy(busy = false) }
            }
        }
    }

    fun skipTo(step: Step) = _ui.update { it.copy(step = step, error = null, cal = null) }

    fun readInfo() = run {
        log("Connecting to the thigh (accept the pairing request)...")
        val thigh = c.pods.connect(Role.THIGH)
        val ti = thigh.getInfo()
        if (ti.role != Role.THIGH) throw IllegalStateException("the thigh device reports role ${ti.role}")
        log("Thigh: Wi-Fi MAC ${ti.macText}, firmware ${ti.firmware}, provisioned ${ti.provisioned}")
        _ui.update { it.copy(thigh = ti) }
        if (ti.provisioned) {
            // A provisioned shank keeps BLE off while it may log: ask the thigh to open it.
            if (thigh.refreshStatus().recording) thigh.stop()
            runCatching { thigh.shankSync() }.onFailure { log("SHANK_SYNC: ${it.userMessage()} (trying the shank anyway)") }
            kotlinx.coroutines.delay(1_500)
        }
        log("Looking for the shank...")
        if (!c.pods.scanFor(Role.SHANK)) throw IllegalStateException("No shank pod advertising. Switch it on (blue LED).")
        val si = c.pods.connect(Role.SHANK).getInfo()
        if (si.role != Role.SHANK) throw IllegalStateException("the shank device reports role ${si.role}")
        log("Shank: Wi-Fi MAC ${si.macText}, firmware ${si.firmware}, provisioned ${si.provisioned}")
        // Stay on INFO so the passkey fields (from the bench-setup label) can be filled in;
        // the INFO step's Continue button moves on to PROVISION.
        _ui.update { it.copy(shank = si) }
    }

    /**
     * Pending pairing state "channel|thighMac|shankMac|shankDone" survives an app restart together
     * with the encrypted keys, so a failed thigh PROVISION is retried with the SAME keys.
     */
    fun provision() = run {
        val pending = c.prefs.pendingPairing?.split('|')
        val channel: Int
        val thighMac: ByteArray
        val shankMac: ByteArray
        var shankDone: Boolean
        val saved = if (pending != null) c.secrets.loadKeys() else null
        val keys: Provisioning.Keys
        if (pending != null && saved != null) {
            keys = saved
            channel = pending[0].toInt()
            thighMac = Mac.parse(pending[1])
            shankMac = Mac.parse(pending[2])
            shankDone = pending[3] == "1"
            log("Resuming the pairing that was in progress")
        } else {
            val ui = _ui.value
            val t = ui.thigh ?: throw IllegalStateException("read both pods first")
            val s = ui.shank ?: throw IllegalStateException("read both pods first")
            channel = CHANNEL
            thighMac = t.mac
            shankMac = s.mac
            shankDone = false
            keys = Provisioning.generateKeys()
            c.secrets.saveKeys(keys)
            c.prefs.pendingPairing = "$channel|${Mac.format(thighMac)}|${Mac.format(shankMac)}|0"
            log("New ESP-NOW keys generated")
        }
        try {
            if (!shankDone) {
                val shank = c.pods.client(Role.SHANK) ?: c.pods.connect(Role.SHANK)
                val blob = Provisioning.pack(Role.SHANK, channel, keys, thighMac, shankMac)
                try {
                    shank.provision(blob)
                } finally {
                    blob.fill(0)
                }
                shankDone = true
                c.prefs.pendingPairing = "$channel|${Mac.format(thighMac)}|${Mac.format(shankMac)}|1"
                log("Shank: pairing stored")
            }
            val thigh = c.pods.connect(Role.THIGH)
            if (thigh.refreshStatus().recording) thigh.stop()
            val blob = Provisioning.pack(Role.THIGH, channel, keys, thighMac, shankMac)
            try {
                thigh.provision(blob)
            } catch (e: Exception) {
                throw IllegalStateException("The shank has the new keys but the thigh does not (${e.userMessage()}). Tap again to retry.")
            } finally {
                blob.fill(0)
            }
            log("Thigh: pairing stored")
            c.secrets.clear()
            c.prefs.pendingPairing = null
            _ui.update { it.copy(step = Step.POWER) }
        } finally {
            keys.wipe()
        }
    }

    fun powerCycled() {
        c.pods.disconnect(Role.THIGH)
        c.pods.disconnect(Role.SHANK)
        skipTo(Step.TIME)
    }

    fun sendTime() = run {
        log("Reconnecting to the thigh...")
        if (!c.pods.scanFor(Role.THIGH)) throw IllegalStateException("Thigh not advertising. Is it on?")
        val thigh = c.pods.connect(Role.THIGH)
        val info = thigh.getInfo()
        if (!info.provisioned || info.pendingReboot) {
            throw IllegalStateException("The thigh still runs without the new pairing: power-cycle it (slide switch).")
        }
        thigh.time()
        log("Thigh: clock set")
        _ui.update { it.copy(step = Step.CAL_THIGH) }
    }

    fun calibrate(role: Role, seconds: Int = 5) = run {
        _ui.update { it.copy(cal = null) }
        val handle: suspend (PodClient) -> PodRecord.Cal = { client ->
            log("${role.name.lowercase()}: keep the pod still for $seconds s...")
            c.ops.calibrate(client, seconds, ::log)
        }
        val cal = if (role == Role.THIGH) handle(c.pods.connect(Role.THIGH)) else c.ops.withShank(::log, handle)
        _ui.update { it.copy(cal = cal) }
        if (cal.ok) {
            c.prefs.updateCalibration(role, Calibration.fromCal(cal))
            log("${role.name.lowercase()}: calibration v${cal.calibVersion} stored")
        } else {
            log("${role.name.lowercase()}: rejected (${cal.statusLabel}). Lay it flat and still, then retry.")
        }
    }

    fun readStoredCal() = run {
        log("Connecting to the pods to read stored calibration...")
        val thighCal = c.pods.connect(Role.THIGH).getCal()
        _ui.update { it.copy(storedCal = thighCal) }
        log("Thigh: stored calibration v${thighCal.calibVersion}, status ${thighCal.statusLabel}")
        val shankCal = c.pods.connect(Role.SHANK).getCal()
        _ui.update { it.copy(storedCal = shankCal) }
        log("Shank: stored calibration v${shankCal.calibVersion}, status ${shankCal.statusLabel}")
    }

    fun finish() {
        c.prefs.setupDone = true
        skipTo(Step.DONE)
    }

    companion object {
        /** ESP-NOW channel (ble_share's default). TODO: let the user pick 1..13 if channel 1 is busy. */
        const val CHANNEL = 1
    }
}

@Composable
fun SetupScreen(container: AppContainer, onDone: () -> Unit) {
    val vm: SetupViewModel = viewModel { SetupViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val steps = SetupViewModel.Step.entries
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(18.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            BrandMark(size = 36.dp)
            Spacer(Modifier.weight(1f))
            if (ui.step != SetupViewModel.Step.DONE) {
                TextButton(onClick = onDone) { Text("Not now", color = Brand.Stone, style = MaterialTheme.typography.labelLarge) }
            }
        }
        StepDots(steps.size, ui.step.ordinal)
        Text(friendlyTitle(ui.step), style = MaterialTheme.typography.headlineMedium, color = Brand.Ink)
        if (ui.busy) LinearProgressIndicator(Modifier.fillMaxWidth(), color = Brand.Forest, trackColor = Brand.Mint)
        ui.error?.let { FriendlyBanner(friendlyError(it), Tone.WARM) }
        when (ui.step) {
            SetupViewModel.Step.INFO -> {
                Illustration(Brand.Mint) { KneeMark(Modifier.size(90.dp), color = Brand.Forest, strokeWidth = 4.dp) }
                Body("Switch both pods on with their slide switch. A new pod glows blue.")
                Body("Your phone will ask for a 6-digit code for each pod. You'll find it on the card in your kit.")
                PrimaryButton("Find my pods", onClick = vm::readInfo, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
            }
            SetupViewModel.Step.PROVISION -> {
                Illustration(Brand.Sky) {
                    Row(horizontalArrangement = Arrangement.spacedBy(14.dp)) { PodBadge("T", Brand.Mint); PodBadge("S", Brand.White) }
                }
                Body("Found both pods. Now they need to get to know each other, so they can talk while you move.")
                PrimaryButton("Introduce my pods", onClick = vm::provision, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
            }
            SetupViewModel.Step.POWER -> {
                Illustration(Brand.Butter) { Text("Off → On", style = MaterialTheme.typography.headlineSmall, color = Brand.Ink) }
                Body("Switch BOTH pods off, then on again. They'll remember each other from now on.")
                PrimaryButton("I've restarted them", onClick = vm::powerCycled, modifier = Modifier.fillMaxWidth())
            }
            SetupViewModel.Step.TIME -> {
                Body("One small thing: we'll set your pods' clock so your sessions get the right dates.")
                PrimaryButton("Set the clock", onClick = vm::sendTime, enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
            }
            SetupViewModel.Step.CAL_THIGH, SetupViewModel.Step.CAL_SHANK -> {
                val role = if (ui.step == SetupViewModel.Step.CAL_THIGH) Role.THIGH else Role.SHANK
                val pod = if (role == Role.THIGH) "thigh pod (T)" else "shin pod (S)"
                Illustration(if (role == Role.THIGH) Brand.Mint else Brand.Sky) {
                    when {
                        ui.busy -> CountdownRing(0.5f, "Still…", size = 120.dp)
                        ui.cal?.ok == true -> Text("✓", style = MaterialTheme.typography.displayMedium, color = Brand.Forest)
                        else -> PodBadge(if (role == Role.THIGH) "T" else "S", Brand.White)
                    }
                }
                Body("Lay the $pod flat on a table and don't touch it for 5 seconds.")
                ui.cal?.let { cal ->
                    if (cal.ok) FriendlyBanner("Thanks, that one's ready.", Tone.GOOD)
                    else FriendlyBanner("It moved a little. Lay it flat and still, then try again.", Tone.NOTICE)
                }
                val next = if (role == Role.THIGH) SetupViewModel.Step.CAL_SHANK else null
                if (ui.cal?.ok == true) {
                    PrimaryButton("Next", onClick = { if (next != null) vm.skipTo(next) else vm.finish() }, enabled = !ui.busy,
                        modifier = Modifier.fillMaxWidth())
                } else {
                    PrimaryButton(if (ui.cal == null) "Start the still check" else "Try again", onClick = { vm.calibrate(role) },
                        enabled = !ui.busy, modifier = Modifier.fillMaxWidth())
                }
                TextButton(onClick = { if (next != null) vm.skipTo(next) else vm.finish() }, enabled = !ui.busy) {
                    Text("Skip for now", color = Brand.Stone, style = MaterialTheme.typography.labelLarge)
                }
            }
            SetupViewModel.Step.DONE -> {
                Illustration(Brand.Peach) { KneeMark(Modifier.size(90.dp), color = Brand.Forest, strokeWidth = 4.dp, angleDeg = 20f) }
                Body("Put on your brace and clip the pods on: T above the knee, S below. Then start your first exercise.")
                PrimaryButton("Go to Today", onClick = onDone, modifier = Modifier.fillMaxWidth())
            }
        }
        if (container.prefs.technicalDetails && ui.log.isNotEmpty()) {
            ByCard(color = Brand.Sand, border = null) {
                Eyebrow("Technical log")
                ui.log.takeLast(30).forEach { Text(it, style = MaterialTheme.typography.bodySmall, color = Brand.Stone) }
            }
        }
    }
}

private fun friendlyTitle(step: SetupViewModel.Step) = when (step) {
    SetupViewModel.Step.INFO -> "Turn on your pods"
    SetupViewModel.Step.PROVISION -> "Introduce your pods"
    SetupViewModel.Step.POWER -> "Restart both pods"
    SetupViewModel.Step.TIME -> "Set the clock"
    SetupViewModel.Step.CAL_THIGH -> "A quick still check: thigh"
    SetupViewModel.Step.CAL_SHANK -> "A quick still check: shin"
    SetupViewModel.Step.DONE -> "You're all set"
}

@Composable
private fun Body(text: String) = Text(text, style = MaterialTheme.typography.bodyLarge, color = Brand.Ink)

@Composable
private fun Illustration(color: androidx.compose.ui.graphics.Color, content: @Composable () -> Unit) {
    Box(
        Modifier.fillMaxWidth().height(180.dp).clip(MaterialTheme.shapes.extraLarge).background(color.copy(alpha = 0.7f)),
        contentAlignment = Alignment.Center,
    ) { content() }
}

@Composable
private fun PodBadge(letter: String, color: androidx.compose.ui.graphics.Color) {
    Box(Modifier.size(72.dp).clip(RoundedCornerShape(22.dp)).background(color), contentAlignment = Alignment.Center) {
        Text(letter, style = MaterialTheme.typography.headlineMedium, color = Brand.ForestDeep)
    }
}
