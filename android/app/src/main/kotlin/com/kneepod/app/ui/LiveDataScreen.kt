package com.kneepod.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.GattConnection
import com.kneepod.app.ble.PodState
import com.kneepod.app.ble.PodTimeoutException
import com.kneepod.app.ui.charts.AngleTrace
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.SecondaryButton
import com.kneepod.app.ui.components.StatCard
import com.kneepod.app.ui.components.StatusChip
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.Calibration
import com.kneepod.protocol.GapReason
import com.kneepod.protocol.KneeAngleEstimator
import com.kneepod.protocol.Role
import com.kneepod.protocol.RowFlags
import com.kneepod.protocol.Si
import com.kneepod.protocol.StreamEntry
import com.kneepod.protocol.assembleStream
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlin.math.PI
import kotlin.math.sqrt

/**
 * Live data whenever the thigh pod is connected: knee angle, thigh and shin tilt, both pods'
 * accelerometer (g) and gyro (deg/s) after calibration, link quality and pod health.
 *
 * It only watches: it never connects, starts or stops recording by itself (the thigh records from
 * boot). Rows exist only while the thigh records (its RAM window), so when it is stopped the screen
 * offers a Start button. The zero here is the app's own (mean of the next second of rows), no MARK is
 * written to the log.
 */
class LiveDataViewModel(private val c: AppContainer) : ViewModel() {
    data class Imu(val accelG: List<Double>, val gyroDps: List<Double>) {
        val accelNorm get() = sqrt(accelG.sumOf { it * it })
    }

    data class Ui(
        val connected: Boolean = false,
        val recording: Boolean? = null,
        val angle: Double? = null,
        val oddAngle: Double? = null,
        val thighTilt: Double? = null,
        val shankTilt: Double? = null,
        val thigh: Imu? = null,
        val shank: Imu? = null,
        val zeroed: Boolean = false,
        val zeroing: Boolean = false,
        val plot: List<Float?> = emptyList(),
        val lastSeq: Long? = null,
        val rows: Long = 0,
        val recentLossPct: Int? = null,
        val linkLostNow: Boolean = false,
        val missing: Long = 0,
        val error: String? = null,
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var job: Job? = null
    private val estimator = KneeAngleEstimator()
    private var thighCal = Calibration.NONE
    private var shankCal = Calibration.NONE
    private val zeroSamples = ArrayList<Double>()
    private val recentLoss = ArrayDeque<Boolean>()

    fun start() {
        if (job?.isActive == true) return
        job = viewModelScope.launch {
            var next: Long? = null
            while (isActive) {
                val thigh = c.pods.client(Role.THIGH)
                if (thigh == null) {
                    next = null
                    estimator.reset()
                    _ui.update { it.copy(connected = false, linkLostNow = false) }
                    delay(1_000)
                    continue
                }
                try {
                    if (next == null) {
                        thighCal = c.prefs.calibration(Role.THIGH)
                        shankCal = c.prefs.calibration(Role.SHANK)
                        estimator.thighCal = thighCal
                        estimator.shankCal = shankCal
                        estimator.reset()
                        val st = thigh.refreshStatus()
                        _ui.update { it.copy(connected = true, recording = st.recording, error = null) }
                        next = st.windowNext ?: 0L
                    }
                    val (entries, summary) = assembleStream(thigh.stream(next), next)
                    consume(entries)
                    next = summary.nextSeq
                    val rec = thigh.status.value?.recording
                    _ui.update { it.copy(connected = true, recording = rec ?: it.recording, error = null) }
                } catch (e: PodTimeoutException) {
                    delay(1_000)
                } catch (e: kotlinx.coroutines.CancellationException) {
                    throw e
                } catch (e: Exception) {
                    // Link dropped or the pod refused: show it, wait for the repository to reconnect.
                    next = null
                    _ui.update { it.copy(error = friendlyError(e.message)) }
                    delay(2_000)
                }
                delay(PULL_MS)
            }
        }
    }

    fun stop() {
        job?.cancel()
        job = null
    }

    fun connect() = c.pods.connectInBackground(Role.THIGH)

    /** The next [ZERO_ROWS] knee angles (leg straight, standing) become 0 deg. */
    fun setZero() {
        zeroSamples.clear()
        _ui.update { it.copy(zeroing = true) }
    }

    /** Starts recording on the thigh (also writes to its log), so there are rows to show. */
    fun startRecording() = viewModelScope.launch {
        try {
            val st = c.pods.connect(Role.THIGH).start()
            _ui.update { it.copy(recording = st.recording, error = null) }
        } catch (e: Exception) {
            _ui.update { it.copy(error = friendlyError(e.message)) }
        }
    }

    private fun imu(raw12: IntArray, from: Int, cal: Calibration): Imu {
        val si = Si.toSi(cal.apply(raw12, from))
        return Imu(
            accelG = (0..2).map { si[it] / com.kneepod.protocol.ImuScale.G_MS2 },
            gyroDps = (3..5).map { si[it] * 180.0 / PI },
        )
    }

    private fun consume(entries: List<StreamEntry>) {
        var u = _ui.value
        val plot = ArrayDeque(u.plot)
        for (e in entries) {
            when (e) {
                is StreamEntry.RowEntry -> {
                    val r = e.row
                    val lost = r.flags and RowFlags.LINK_LOSS != 0
                    val raw = estimator.rawFlexion(r.raw, r.flags, r.tMs)
                    if (u.zeroing && raw != null) {
                        zeroSamples += raw
                        if (zeroSamples.size >= ZERO_ROWS) {
                            estimator.zeroDeg = zeroSamples.average()
                            zeroSamples.clear()
                            u = u.copy(zeroing = false, zeroed = true)
                        }
                    }
                    val rawAngle = raw?.minus(estimator.zeroDeg)
                    val angle = com.kneepod.protocol.KneeRange.shown(rawAngle)
                    val odd = rawAngle != null && angle == null
                    plot.addLast(angle?.toFloat())
                    recentLoss.addLast(lost)
                    while (recentLoss.size > LOSS_WINDOW) recentLoss.removeFirst()
                    u = u.copy(
                        angle = if (odd) null else angle ?: u.angle,
                        oddAngle = if (odd) rawAngle else if (angle != null) null else u.oddAngle,
                        thighTilt = estimator.thighDeg,
                        shankTilt = if (lost) u.shankTilt else estimator.shankDeg,
                        thigh = imu(r.raw, 0, thighCal),
                        shank = if (lost) u.shank else imu(r.raw, 6, shankCal),
                        lastSeq = r.seq, rows = u.rows + 1, linkLostNow = lost,
                        recentLossPct = (100 * recentLoss.count { it } / recentLoss.size),
                    )
                }
                is StreamEntry.GapEntry -> {
                    if (e.reason != GapReason.AGED_OUT) repeat(minOf(e.count, PLOT_POINTS.toLong()).toInt()) { plot.addLast(null) }
                    u = u.copy(missing = u.missing + e.count)
                    estimator.reset()
                }
                is StreamEntry.EventEntry -> Unit
            }
        }
        while (plot.size > PLOT_POINTS) plot.removeFirst()
        _ui.value = u.copy(plot = plot.toList())
    }

    override fun onCleared() = stop()

    companion object {
        const val PULL_MS = 250L
        // In rows at the pods' rate (fw 1.1+: 25 Hz): 10 s of plot, 1 s for the zero.
        const val PLOT_POINTS = 10 * com.kneepod.protocol.ImuScale.SAMPLE_HZ
        const val ZERO_ROWS = com.kneepod.protocol.ImuScale.SAMPLE_HZ
        const val LOSS_WINDOW = 5 * com.kneepod.protocol.ImuScale.SAMPLE_HZ // 5 s
    }
}

private fun fmt(v: Double?, digits: Int = 0) = v?.let { "%.${digits}f".format(it) } ?: "–"

/** Compact live card for Today: shown only while the thigh pod is connected. */
@Composable
fun LiveNowCard(container: AppContainer, onOpen: () -> Unit) {
    val vm: LiveDataViewModel = viewModel(key = "live_now") { LiveDataViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    DisposableEffect(Unit) {
        vm.start()
        onDispose { vm.stop() }
    }
    ByCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Eyebrow("Live now", Modifier.weight(1f))
            StatusChip(
                when {
                    ui.oddAngle != null -> "Check the pods"
                    ui.recording == false -> "Not recording"
                    ui.linkLostNow -> "Shin pod not heard"
                    ui.rows > 0 -> "Live"
                    else -> "Waiting for data…"
                },
                when {
                    ui.oddAngle != null -> Tone.WARM
                    ui.recording == false || ui.linkLostNow -> Tone.NOTICE
                    ui.rows > 0 -> Tone.GOOD
                    else -> Tone.INFO
                },
            )
        }
        Row(Modifier.fillMaxWidth().padding(top = 10.dp), verticalAlignment = Alignment.Bottom) {
            Column(Modifier.weight(1f)) {
                Text(ui.angle?.let { "${it.toInt()}°" } ?: "–", style = MaterialTheme.typography.displaySmall, color = Brand.Forest)
                Text(if (ui.zeroed) "knee bend" else "knee bend (no zero set)", style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
            }
            Column(horizontalAlignment = Alignment.End) {
                Text("Thigh ${fmt(ui.thighTilt)}°", style = MaterialTheme.typography.bodyMedium, color = Brand.Ink)
                Text("Shin ${fmt(ui.shankTilt)}°", style = MaterialTheme.typography.bodyMedium, color = Brand.Ink)
            }
        }
        AngleTrace(ui.plot, null, Modifier.fillMaxWidth().height(90.dp).padding(top = 10.dp),
            capacity = LiveDataViewModel.PLOT_POINTS, summary = "Knee angle, last 10 seconds")
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
            if (ui.recording == false) TextButton(onClick = { vm.startRecording() }) { Text("Start recording", color = Brand.Forest) }
            TextButton(onClick = onOpen) { Text("All live data", color = Brand.Forest) }
        }
    }
}

/** Full live-data page: angle, tilts, raw sensors (calibrated, SI), link and pod health. */
@Composable
fun LiveDataScreen(container: AppContainer, onBack: () -> Unit, onRecalibrate: () -> Unit = {}) {
    val vm: LiveDataViewModel = viewModel { LiveDataViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val pods by container.pods.pods.collectAsStateWithLifecycle()
    DisposableEffect(Unit) {
        vm.start()
        onDispose { vm.stop() }
    }
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back", tint = Brand.Ink) }
            Text("Live data", style = MaterialTheme.typography.titleLarge, color = Brand.Ink, modifier = Modifier.weight(1f))
            StatusChip(
                when {
                    !ui.connected -> "Not connected"
                    ui.recording == false -> "Not recording"
                    else -> "Live"
                },
                if (ui.connected && ui.recording != false) Tone.GOOD else Tone.NOTICE,
            )
        }

        when {
            !ui.connected -> FriendlyBanner("The thigh pod is not connected.", Tone.NOTICE, action = "Connect", onAction = vm::connect)
            ui.recording == false -> FriendlyBanner(
                "The thigh pod is not recording, so there is no live data. Starting it also records to the pod's log.",
                Tone.NOTICE, action = "Start", onAction = { vm.startRecording() },
            )
        }
        ui.error?.let { FriendlyBanner(it, Tone.WARM) }
        if (ui.linkLostNow) FriendlyBanner("No data from the shin pod right now (out of range or off).", Tone.NOTICE)
        ui.oddAngle?.let { OddAngleBanner(it) }

        ByCard {
            Text(ui.angle?.let { "${it.toInt()}°" } ?: "–", style = MaterialTheme.typography.displayMedium, color = Brand.Forest,
                modifier = Modifier.fillMaxWidth(), textAlign = TextAlign.Center)
            Text(
                when {
                    ui.zeroing -> "Hold your leg straight and still…"
                    ui.zeroed -> "knee bend (0° = your straight leg)"
                    else -> "knee bend, not zeroed: stand straight and tap Set zero"
                },
                style = MaterialTheme.typography.bodySmall, color = Brand.Stone, modifier = Modifier.fillMaxWidth(), textAlign = TextAlign.Center,
            )
            Spacer(Modifier.height(10.dp))
            AngleTrace(ui.plot, null, Modifier.fillMaxWidth().height(150.dp), capacity = LiveDataViewModel.PLOT_POINTS,
                summary = "Knee angle over the last 10 seconds")
            SecondaryButton(if (ui.zeroing) "Setting zero…" else "Set zero (leg straight)", onClick = vm::setZero,
                enabled = ui.connected && !ui.zeroing, modifier = Modifier.fillMaxWidth().padding(top = 10.dp))
        }

        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            StatCard("Thigh tilt", fmt(ui.thighTilt), Modifier.weight(1f), unit = "°", color = Brand.Mint.copy(alpha = 0.6f))
            StatCard("Shin tilt", fmt(ui.shankTilt), Modifier.weight(1f), unit = "°", color = Brand.Sky.copy(alpha = 0.6f))
        }

        ImuCard("Thigh pod sensor", ui.thigh)
        ImuCard("Shin pod sensor", ui.shank)

        ByCard {
            Eyebrow("Link")
            DetailRow("Rows received", ui.rows.toString())
            DetailRow("Last seq", ui.lastSeq?.toString() ?: "–")
            DetailRow("Shin rows missing (last 5 s)", ui.recentLossPct?.let { "$it %" } ?: "–")
            DetailRow("Rows skipped by the phone", ui.missing.toString())
        }

        TextButton(onClick = onRecalibrate) {
            Text("Angles drift while you're still? Recalibrate the pods", color = Brand.Forest)
        }
        PodHealthCard(pods.getValue(Role.THIGH), "Thigh pod")
        PodHealthCard(pods.getValue(Role.SHANK), "Shin pod")
        Text(
            "The shin pod's own status is only available while it is not logging; during a recording its data arrives through the thigh pod.",
            style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
        )
    }
}

@Composable
private fun ImuCard(title: String, imu: LiveDataViewModel.Imu?) {
    ByCard {
        Eyebrow(title)
        Spacer(Modifier.height(6.dp))
        AxisRow("", "x", "y", "z", header = true)
        AxisRow("Accel (g)", fmt(imu?.accelG?.get(0), 2), fmt(imu?.accelG?.get(1), 2), fmt(imu?.accelG?.get(2), 2))
        AxisRow("Gyro (°/s)", fmt(imu?.gyroDps?.get(0), 1), fmt(imu?.gyroDps?.get(1), 1), fmt(imu?.gyroDps?.get(2), 1))
        DetailRow("|accel|", imu?.let { "%.2f g".format(it.accelNorm) } ?: "–")
    }
}

@Composable
private fun AxisRow(label: String, x: String, y: String, z: String, header: Boolean = false) {
    val style = if (header) MaterialTheme.typography.labelMedium else MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace)
    val color = if (header) Brand.Stone else Brand.Ink
    Row(Modifier.fillMaxWidth().padding(vertical = 3.dp)) {
        Text(label, style = MaterialTheme.typography.bodyMedium, color = Brand.Stone, modifier = Modifier.weight(1.4f))
        for (v in listOf(x, y, z)) Text(v, style = style, color = color, modifier = Modifier.weight(1f), textAlign = TextAlign.End)
    }
}

@Composable
private fun PodHealthCard(p: PodState, title: String) {
    val s = p.status
    ByCard {
        Eyebrow(title)
        DetailRow("Connection", when (p.link) {
            GattConnection.State.READY -> "connected"
            GattConnection.State.DISCONNECTED -> "not connected"
            else -> p.link.name.lowercase()
        })
        if (s != null) {
            DetailRow("Battery", if (s.batteryMv > 0) "%.2f V".format(s.batteryMv / 1000.0) else "no reading (USB?)")
            DetailRow("Sensor", if (s.imuOk) "ok" else "not working")
            DetailRow("Recording", if (s.recording) "yes" else "no")
            DetailRow("Session", s.sessionCounter.toString())
            DetailRow("Recordings not yet saved", s.unsyncedSegments.toString())
            DetailRow("Log space free", "${s.freeBytes / 1024} KiB")
            DetailRow("Firmware", "${s.fwMajor}.${s.fwMinor}")
        }
    }
}
