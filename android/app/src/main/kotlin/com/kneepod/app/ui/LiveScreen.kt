package com.kneepod.app.ui

import android.view.HapticFeedbackConstants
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
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.ble.PodTimeoutException
import com.kneepod.app.data.Move
import com.kneepod.app.data.RepCounter
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.charts.AngleDial
import com.kneepod.app.ui.charts.AngleTrace
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.ChoiceCard
import com.kneepod.app.ui.components.CountdownRing
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.SecondaryButton
import com.kneepod.app.ui.components.StatCard
import com.kneepod.app.ui.components.StatusChip
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.GapReason
import com.kneepod.protocol.KneeAngleEstimator
import com.kneepod.protocol.MarkKind
import com.kneepod.protocol.Role
import com.kneepod.protocol.RowFlags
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

/**
 * The exercise flow: CHOOSE an exercise, GET READY (stand tall: the standing zero), LIVE (dial,
 * cues, reps, trace) and a SUMMARY. The thigh streams its RAM window; recording starts with the
 * set and stops at Finish, so each set is its own session in Progress.
 */
class LiveViewModel(private val c: AppContainer) : ViewModel() {
    enum class Phase { CHOOSE, READY, LIVE, SUMMARY }

    data class Ui(
        val phase: Phase = Phase.CHOOSE,
        val move: Move? = null,
        val streaming: Boolean = false,
        val recording: Boolean = false,
        val lastSeq: Long? = null,
        val angle: Double? = null,
        /** Last reading outside what a knee can do (KneeRange), until a real one arrives. */
        val oddAngle: Double? = null,
        val zeroed: Boolean = false,
        val zeroProgress: Float = 0f,
        val rows: Long = 0,
        val linkLoss: Long = 0,
        val missing: Long = 0,
        val linkLostNow: Boolean = false,
        val thighRaw: List<Int> = emptyList(),
        val shankRaw: List<Int> = emptyList(),
        val plot: List<Float?> = emptyList(),
        val reps: Int = 0,
        val setBest: Float? = null,
        val setStraightest: Float? = null,
        val setStartMs: Long = 0,
        val setSeconds: Int = 0,
        val session: Long? = null,
        val feeling: Int? = null,
        val busy: Boolean = false,
        val error: String? = null,
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var job: Job? = null
    private val estimator = KneeAngleEstimator()
    private var zeroFromSeq: Long? = null
    private val zeroSamples = ArrayList<Double>()
    private var reps = RepCounter(null)

    fun start() {
        if (job?.isActive == true) return
        job = viewModelScope.launch {
            _ui.update { it.copy(streaming = true, error = null) }
            try {
                val thigh = c.pods.connect(Role.THIGH)
                estimator.thighCal = c.prefs.calibration(Role.THIGH)
                estimator.shankCal = c.prefs.calibration(Role.SHANK)
                estimator.reset()
                val st = thigh.refreshStatus()
                _ui.update { it.copy(recording = st.recording, session = st.sessionCounter) }
                var next = st.windowNext ?: 0L
                while (isActive) {
                    try {
                        val (entries, summary) = assembleStream(thigh.stream(next), next)
                        consume(entries)
                        next = summary.nextSeq
                        _ui.update { it.copy(error = null) }
                    } catch (e: PodTimeoutException) {
                        delay(1_000)
                    }
                    thigh.status.value?.let { s -> _ui.update { it.copy(recording = s.recording, session = s.sessionCounter) } }
                    val u = _ui.value
                    if (u.phase == Phase.LIVE) _ui.update { it.copy(setSeconds = ((System.currentTimeMillis() - u.setStartMs) / 1000).toInt()) }
                    delay(PULL_MS)
                }
            } catch (e: Exception) {
                _ui.update { it.copy(error = friendlyError(e.message)) }
            } finally {
                _ui.update { it.copy(streaming = false) }
            }
        }
    }

    fun stop() {
        job?.cancel()
        job = null
    }

    private fun consume(entries: List<StreamEntry>) {
        var u = _ui.value
        val plot = ArrayDeque(u.plot)
        for (e in entries) {
            when (e) {
                is StreamEntry.RowEntry -> {
                    val r = e.row
                    val raw = estimator.rawFlexion(r.raw, r.flags, r.tMs)
                    val z = zeroFromSeq
                    if (z != null && r.seq >= z && raw != null) {
                        zeroSamples += raw
                        u = u.copy(zeroProgress = zeroSamples.size / ZERO_ROWS.toFloat())
                        if (zeroSamples.size >= ZERO_ROWS) {
                            estimator.zeroDeg = zeroSamples.average()
                            zeroFromSeq = null
                            zeroSamples.clear()
                            u = beginLive(u.copy(zeroed = true, zeroProgress = 1f))
                        }
                    }
                    val rawAngle = raw?.minus(estimator.zeroDeg)
                    // Never negative, never impossible: see KneeRange.
                    val angle = com.kneepod.protocol.KneeRange.shown(rawAngle)
                    val odd = rawAngle != null && angle == null
                    plot.addLast(angle?.toFloat())
                    val lost = r.flags and RowFlags.LINK_LOSS != 0
                    if (u.phase == Phase.LIVE && angle != null) {
                        reps.update(angle)
                        val a = angle.toFloat()
                        u = u.copy(
                            reps = reps.reps,
                            setBest = maxOf(u.setBest ?: a, a),
                            setStraightest = minOf(u.setStraightest ?: a, a).coerceAtLeast(0f),
                        )
                    }
                    u = u.copy(
                        lastSeq = r.seq, angle = if (odd) null else angle ?: u.angle,
                        oddAngle = if (odd) rawAngle else if (angle != null) null else u.oddAngle,
                        rows = u.rows + 1, linkLostNow = lost,
                        linkLoss = u.linkLoss + if (lost) 1 else 0,
                        thighRaw = r.raw.take(6), shankRaw = r.raw.drop(6),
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

    private fun beginLive(u: Ui): Ui {
        reps = RepCounter(u.move)
        return u.copy(phase = Phase.LIVE, reps = 0, setBest = null, setStraightest = null,
            setStartMs = System.currentTimeMillis(), setSeconds = 0, feeling = null)
    }

    private fun command(block: suspend () -> Unit) = viewModelScope.launch {
        _ui.update { it.copy(busy = true) }
        try {
            block()
        } catch (e: Exception) {
            _ui.update { it.copy(error = friendlyError(e.message)) }
        } finally {
            _ui.update { it.copy(busy = false) }
        }
    }

    /** CHOOSE -> READY: set the exercise on the thigh, start recording, mark the standing zero. */
    fun choose(move: Move) {
        _ui.update { it.copy(move = move, phase = Phase.READY, zeroProgress = 0f, error = null) }
        start()
        command {
            val thigh = c.pods.connect(Role.THIGH)
            thigh.setExercise(move.exercise)
            if (!thigh.refreshStatus().recording) thigh.start()
            val mark = thigh.mark(MarkKind.STANDING_ZERO)
            zeroFromSeq = mark.seq
            zeroSamples.clear()
            val st = thigh.refreshStatus()
            _ui.update { it.copy(recording = st.recording, session = st.sessionCounter) }
        }
    }

    /** Skip the standing zero (angles stay relative to the last zero). */
    fun skipReady() {
        zeroFromSeq = null
        _ui.update { beginLive(it) }
    }

    /** LIVE -> SUMMARY: stop recording so the set is saved as its own session. */
    fun finish() {
        _ui.update { it.copy(phase = Phase.SUMMARY) }
        command {
            val st = c.pods.connect(Role.THIGH).stop()
            _ui.update { it.copy(recording = st.recording) }
        }
    }

    fun setFeeling(v: Int) {
        _ui.value.session?.let { c.prefs.setFeeling(it, v) }
        _ui.update { it.copy(feeling = v) }
    }

    fun again() = _ui.value.move?.let(::choose)

    fun done() = _ui.update { it.copy(phase = Phase.CHOOSE, move = null) }

    fun back() {
        if (_ui.value.phase == Phase.READY) zeroFromSeq = null
        _ui.update { it.copy(phase = Phase.CHOOSE) }
    }

    override fun onCleared() = stop()

    companion object {
        const val PULL_MS = 250L
        // In rows at the pods' rate (fw 1.1+: 25 Hz): 10 s of plot, 1 s for the zero.
        const val PLOT_POINTS = 10 * com.kneepod.protocol.ImuScale.SAMPLE_HZ
        const val ZERO_ROWS = com.kneepod.protocol.ImuScale.SAMPLE_HZ
    }
}

@Composable
fun ExerciseScreen(container: AppContainer, preselect: Move? = null, onPreselectUsed: () -> Unit = {}) {
    val vm: LiveViewModel = viewModel { LiveViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    DisposableEffect(Unit) {
        vm.start()
        onDispose { vm.stop() }
    }
    LaunchedEffect(preselect) {
        if (preselect != null && ui.phase == LiveViewModel.Phase.CHOOSE) vm.choose(preselect)
        if (preselect != null) onPreselectUsed()
    }
    val technical = container.prefs.technicalDetails
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        when (ui.phase) {
            LiveViewModel.Phase.CHOOSE -> Choose(vm::choose)
            LiveViewModel.Phase.READY -> Ready(ui, vm::back, vm::skipReady)
            LiveViewModel.Phase.LIVE -> Live(ui, container.prefs.cueSounds, vm::finish)
            LiveViewModel.Phase.SUMMARY -> Summary(ui, vm::setFeeling, vm::done, vm::again)
        }
        ui.error?.let { FriendlyBanner(it, Tone.WARM, action = "Retry", onAction = { vm.start() }) }
        if (technical) {
            ByCard(color = Brand.Sand, border = null) {
                Eyebrow("Technical details")
                DetailRow("Stream", if (ui.streaming) "on" else "off")
                DetailRow("Recording", ui.recording.toString())
                DetailRow("Session", ui.session?.toString() ?: "-")
                DetailRow("Last seq", ui.lastSeq?.toString() ?: "-")
                DetailRow("Rows / link-loss / missing", "${ui.rows} / ${ui.linkLoss} / ${ui.missing}")
                DetailRow("Thigh raw", ui.thighRaw.joinToString())
                DetailRow("Shin raw", ui.shankRaw.joinToString())
            }
        }
    }
}

@Composable
private fun Choose(onChoose: (Move) -> Unit) {
    Column {
        Eyebrow("Exercise")
        Text("What are we doing today?", style = MaterialTheme.typography.headlineMedium, color = Brand.Ink,
            modifier = Modifier.padding(top = 6.dp))
        Text("Pick the one your physio gave you. Go slowly; there's no rush.",
            style = MaterialTheme.typography.bodyLarge, color = Brand.Stone, modifier = Modifier.padding(top = 4.dp))
    }
    val colors = listOf(Brand.Mint.copy(alpha = 0.7f), Brand.Sky.copy(alpha = 0.7f), Brand.Peach.copy(alpha = 0.6f))
    Move.entries.forEachIndexed { i, m ->
        ChoiceCard(m.title, "${m.subtitle}\n${m.aim}", colors[i], art = {
            KneeMark(Modifier.size(44.dp), color = Brand.Forest, strokeWidth = 3.dp,
                angleDeg = when (m) { Move.BENDS -> 80f; Move.STRAIGHTEN -> 12f; Move.WALK -> 40f })
        }, onClick = { onChoose(m) })
    }
    FriendlyBanner("Put your brace on and clip the pods on first: T above the knee, S below.", Tone.INFO)
}

@Composable
private fun Ready(ui: LiveViewModel.Ui, onBack: () -> Unit, onSkip: () -> Unit) {
    Header(ui.move?.title ?: "Get ready", onBack)
    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally) {
        Spacer(Modifier.height(12.dp))
        Text("Stand tall and still", style = MaterialTheme.typography.headlineMedium, color = Brand.Ink, textAlign = TextAlign.Center)
        Text("Keep your leg straight for a moment. This is your starting point.",
            style = MaterialTheme.typography.bodyLarge, color = Brand.Stone, textAlign = TextAlign.Center,
            modifier = Modifier.padding(top = 6.dp, bottom = 28.dp))
        CountdownRing(ui.zeroProgress, if (ui.zeroProgress >= 1f) "✓" else if (ui.busy) "…" else "Hold", size = 190.dp)
        Spacer(Modifier.height(28.dp))
        Text(
            if (!ui.streaming) "Connecting to your pods…" else "Starts by itself when you're still.",
            style = MaterialTheme.typography.bodyMedium, color = Brand.Stone,
        )
        TextButton(onClick = onSkip) { Text("Skip this step", color = Brand.Forest, style = MaterialTheme.typography.labelLarge) }
    }
}

@Composable
private fun Live(ui: LiveViewModel.Ui, vibrate: Boolean, onFinish: () -> Unit) {
    val move = ui.move
    val target = move?.target
    val a = ui.angle?.toFloat()
    val cue = cueFor(move, a)
    val view = LocalView.current
    LaunchedEffect(ui.reps) { if (vibrate && ui.reps > 0) view.performHapticFeedback(HapticFeedbackConstants.CONFIRM) }

    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Eyebrow("Exercise")
            Text(move?.title ?: "Live", style = MaterialTheme.typography.headlineSmall, color = Brand.Ink)
        }
        StatusChip(formatTime(ui.setSeconds), Tone.NEUTRAL)
    }
    ByCard(padding = androidx.compose.foundation.layout.PaddingValues(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 20.dp)) {
        AngleDial(a, target, Modifier.fillMaxWidth()) {
            Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.padding(bottom = 4.dp)) {
                Text(a?.let { "${it.toInt()}°" } ?: "–", style = MaterialTheme.typography.displayMedium, color = Brand.Forest)
                Text("knee bend", style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
            }
        }
        Box(Modifier.fillMaxWidth().padding(top = 14.dp), contentAlignment = Alignment.Center) {
            StatusChip(cue.text, cue.tone)
        }
    }
    if (ui.linkLostNow) FriendlyBanner("Lost the shin pod for a moment. Keep going, we'll catch up.", Tone.NOTICE)
    ui.oddAngle?.let { OddAngleBanner(it) }
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        StatCard(if (move == Move.WALK) "Steps" else "Reps", "${ui.reps}", Modifier.weight(1f), color = Brand.Mint.copy(alpha = 0.6f))
        StatCard(
            if (move == Move.STRAIGHTEN) "Straightest" else "Best bend",
            (if (move == Move.STRAIGHTEN) ui.setStraightest else ui.setBest)?.let { "${it.toInt()}" } ?: "–",
            Modifier.weight(1f), unit = "°", color = Brand.Sky.copy(alpha = 0.6f),
        )
    }
    ByCard {
        Eyebrow("Last 10 seconds")
        Spacer(Modifier.height(10.dp))
        AngleTrace(
            ui.plot, target, Modifier.fillMaxWidth().height(150.dp), capacity = LiveViewModel.PLOT_POINTS,
            summary = "Knee angle over the last 10 seconds" + (a?.let { ", now ${it.toInt()} degrees" } ?: ""),
        )
        if (!ui.zeroed) Text("No starting point set: angles may be a little off.", style = MaterialTheme.typography.bodySmall,
            color = Brand.Stone, modifier = Modifier.padding(top = 8.dp))
    }
    PrimaryButton("Finish", onClick = onFinish, modifier = Modifier.fillMaxWidth())
}

private fun cueFor(move: Move?, a: Float?): com.kneepod.app.ui.Friendly {
    if (a == null) return Friendly("Finding your knee…", Tone.INFO)
    val t = move?.target ?: return Friendly("Nice and steady", Tone.GOOD)
    return when (move) {
        Move.BENDS -> when {
            a < t.low * 0.4f -> Friendly("Ready when you are", Tone.NEUTRAL)
            a < t.low -> Friendly("Bend a little more", Tone.INFO)
            a <= t.high -> Friendly("You're in range ✓", Tone.GOOD)
            else -> Friendly("That's plenty, ease back", Tone.WARM)
        }
        Move.STRAIGHTEN -> when {
            a <= t.high -> Friendly("Nice and straight ✓", Tone.GOOD)
            a <= 25f -> Friendly("Almost there", Tone.INFO)
            else -> Friendly("Straighten slowly", Tone.NEUTRAL)
        }
        else -> Friendly("Nice and steady", Tone.GOOD)
    }
}

@Composable
private fun Summary(ui: LiveViewModel.Ui, onFeeling: (Int) -> Unit, onDone: () -> Unit, onAgain: () -> Unit) {
    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally) {
        Spacer(Modifier.height(8.dp))
        KneeMark(Modifier.size(80.dp), color = Brand.Forest, strokeWidth = 4.dp, angleDeg = 70f)
        Text("Nice work.", style = MaterialTheme.typography.headlineLarge, color = Brand.Ink, modifier = Modifier.padding(top = 8.dp))
        Text("${ui.move?.title ?: "Exercise"} · ${formatTime(ui.setSeconds)}", style = MaterialTheme.typography.bodyLarge, color = Brand.Stone)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        StatCard(if (ui.move == Move.WALK) "Steps" else "Reps", "${ui.reps}", Modifier.weight(1f), color = Brand.Mint.copy(alpha = 0.6f))
        StatCard("Best bend", ui.setBest?.let { "${it.toInt()}" } ?: "–", Modifier.weight(1f), unit = "°", color = Brand.Sky.copy(alpha = 0.6f))
        StatCard("Straightest", ui.setStraightest?.let { "${it.toInt()}" } ?: "–", Modifier.weight(1f), unit = "°", color = Brand.Peach.copy(alpha = 0.5f))
    }
    ByCard {
        Text("How did your knee feel?", style = MaterialTheme.typography.titleMedium, color = Brand.Ink)
        Spacer(Modifier.height(12.dp))
        FeelingPicker(ui.feeling, onFeeling)
        Text("This helps you and your physio see how things are going.", style = MaterialTheme.typography.bodySmall,
            color = Brand.Stone, modifier = Modifier.padding(top = 10.dp))
    }
    PrimaryButton("Done", onClick = onDone, modifier = Modifier.fillMaxWidth())
    SecondaryButton("Do another set", onClick = onAgain, modifier = Modifier.fillMaxWidth())
}

val FEELINGS = listOf("😣" to "Sore", "🙁" to "Not great", "😐" to "Okay", "🙂" to "Good", "😄" to "Great")

@Composable
fun FeelingPicker(value: Int?, onPick: (Int) -> Unit) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
        FEELINGS.forEachIndexed { i, (face, label) ->
            val v = i + 1
            val selected = value == v
            Surface(
                onClick = { onPick(v) }, shape = CircleShape,
                color = if (selected) Brand.Mint else Brand.Sand,
                border = if (selected) androidx.compose.foundation.BorderStroke(2.dp, Brand.Forest) else null,
            ) {
                Column(Modifier.width(58.dp).padding(vertical = 8.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(face, style = MaterialTheme.typography.headlineSmall)
                    Text(label, style = MaterialTheme.typography.labelSmall, color = Brand.Stone, textAlign = TextAlign.Center, maxLines = 1)
                }
            }
        }
    }
}

@Composable
private fun Header(title: String, onBack: () -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = onBack, modifier = Modifier.clip(CircleShape)) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back", tint = Brand.Ink)
        }
        Text(title, style = MaterialTheme.typography.titleLarge, color = Brand.Ink)
    }
}

fun formatTime(seconds: Int): String = "%d:%02d".format(seconds / 60, seconds % 60)

/** Shown instead of a number when the reading is not something a knee can do (KneeRange). */
@Composable
fun OddAngleBanner(raw: Double) {
    FriendlyBanner(
        "Whoa, ${raw.toInt()}° isn't something a knee can do. Is a pod loose, slipped, or on the wrong way round? " +
            "T goes above the knee, S below, both facing forward.",
        Tone.WARM,
    )
}
